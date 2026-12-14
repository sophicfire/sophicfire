// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39I (docs/commands/callout.md): callouts in the window. The viewports draw them (CalloutView.cpp); here the
// mouse on them (hover shows the scope; a click on the badge selects one and shows its region's points; drag a point,
// a bubble; Shift toggles points; a window over points picks them; a double click edits the text or puts a point on a
// region's edge), the right-click menu, the keys while dragging (a number for an exact distance, Escape puts it back,
// Delete takes picked points away), the View menu's Callouts, and the MCP tool `callouts` (list / add / update / reply /
// delete / select). Every change is one undo step.
#include "MainWindow.h"

#include <QClipboard>
#include <QGuiApplication>

#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QActionGroup>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QToolBar>
#include <QStatusBar>

#include <cmath>
#include <cstdio>

#include "CalloutView.h"
#include "CalloutsPanel.h"
#include "PlaceholderIcon.h"
#include "ControlServer.h"
#include "Language.h"
#include "ViewportWidget.h"
#include "core/Callouts.h"
#include "core/ObjectInfo.h"
#include "core/MeshSubDParts.h"
#include "core/PartNames.h"
#include "core/PointInput.h"
#include "core/Snap.h"

namespace {

QJsonObject calloutFail(const QString& why) { return {{"ok", false}, {"error", why}}; }

QJsonValue fromCore(const dn::json::Value& v)
{
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString("[" + dn::json::write(v) + "]"));
    return d.array().isEmpty() ? QJsonValue() : d.array().first();
}

dn::json::Value toCore(const QJsonValue& v)
{
    const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    const auto parsed = dn::json::parse(text.toStdString());
    return parsed && parsed->isArray() && !parsed->items.empty() ? parsed->items.front() : dn::json::Value();
}

std::optional<ON_3dPoint> pointOf(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() < 2 || a.size() > 3) return std::nullopt;
    for (const auto& x : a)
        if (!x.isDouble()) return std::nullopt;
    return ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a.size() > 2 ? a[2].toDouble() : 0.0);
}

// A drag in progress on a callout.
struct CalloutDrag {
    enum class Kind { None, Points, Bubble, Box } kind = Kind::None;
    ViewportWidget* vp = nullptr;
    QPointF start;
    int number = 0;
    int handle = -100;
    dn::CalloutRegion from;
    ON_3dPoint grab = ON_3dPoint::UnsetPoint;
    ON_3dVector lastMove = ON_3dVector::ZeroVector;
    QString typed;  // a number typed while dragging: the exact distance
    bool moved = false;
    bool shift = false;
    qint64 liveAt = 0;
};
CalloutDrag g_drag;
QLabel* g_status = nullptr;
QPointer<QLineEdit> g_field;  // the text field (a bubble's text, or the Callout command's)
QPointer<QAction> g_showCallouts;  // View > Callouts > Show Callouts (card 39I2: the panel's Show / Hide works it)

// The picked region's points moved by d (a sphere: its centre, or its radius to `grab + d`).
dn::CalloutRegion moved(const dn::CalloutRegion& r, const std::set<int>& points, int handle, const ON_3dPoint& grab, const ON_3dVector& d)
{
    dn::CalloutRegion out = r;
    if (out.shape == dn::CalloutRegion::Shape::Sphere) {
        if (handle == -2) out.radius = std::max(1e-6, out.centre.DistanceTo(grab + d));
        else out.centre = out.centre + d;
        return out;
    }
    if (auto* pts = out.points())
        for (int i : points)
            if (i >= 0 && size_t(i) < pts->size()) (*pts)[size_t(i)] = (*pts)[size_t(i)] + d;
    return out;
}

std::string sizeText(const dn::Document& doc, const dn::CalloutRegion& r)
{
    if (r.shape == dn::CalloutRegion::Shape::Sphere) return "radius " + dn::lengthText(doc, r.radius);
    const ON_BoundingBox b = dn::regionBox(r);
    if (!b.IsValid()) return {};
    const ON_3dVector d = b.Diagonal();
    return dn::lengthText(doc, d.x) + " x " + dn::lengthText(doc, d.y) + " x " + dn::lengthText(doc, d.z);
}

class CalloutKeys : public QObject {
public:
    explicit CalloutKeys(MainWindow* w) : QObject(w), m_w(w) {}
    std::function<bool(QKeyEvent*)> handle;

protected:
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (e->type() == QEvent::KeyPress && handle) return handle(static_cast<QKeyEvent*>(e));
        return false;
    }

private:
    MainWindow* m_w;
};

}  // namespace

// ---------------------------------------------------------------- the View menu, the status bar, the hooks

void MainWindow::setupCallouts(QMenu* viewMenu)
{
    QMenu* sub = viewMenu->addMenu(qtr("Callouts"));
    QAction* show = sub->addAction(qtr("Show Callouts"));
    show->setCheckable(true);
    show->setChecked(calloutUi().shown);
    g_showCallouts = show;
    connect(show, &QAction::toggled, this, [this](bool on) {
        calloutUi().shown = on;
        if (!on) calloutUi().selected = calloutUi().hover = 0;
        for (auto* v : m_viewports) v->update();
        updateCalloutStatus();
        syncCalloutsPanel();
    });
    sub->addAction(qtr("Delete Done Callouts"), this, [this] { deleteDoneCallouts(); });
    m_runner.setCameraNow([this](ON_3dPoint& eye, ON_3dPoint& target) {
        if (ViewportWidget* vp = activeViewport()) {
            eye = vp->cameraLocation();
            target = vp->targetPoint();
        }
    });
    auto* keys = new CalloutKeys(this);
    keys->handle = [this](QKeyEvent* e) { return calloutKey(e); };
    qApp->installEventFilter(keys);
    g_status = new QLabel(statusBar());
    g_status->setStyleSheet(QStringLiteral("color: palette(mid); padding: 0 6px;"));
    statusBar()->addPermanentWidget(g_status);
    g_status->hide();
}

void MainWindow::updateCalloutStatus()
{
    if (!g_status) return;
    const int n = int(m_doc.callouts().items.size());
    if (!calloutUi().shown && n > 0) {
        g_status->setText(qtr("%1 callouts hidden", n));
        g_status->show();
    } else {
        g_status->hide();
    }
}

// ---------------------------------------------------------------- the mouse

namespace {
// What is under `at` in this viewport: the callout and the part of it (1 badge, 2 bubble, 3 a handle, 4 an edge).
struct Under {
    int number = 0;
    int what = 0;
    int handle = -100;
    std::pair<int, int> edge{-1, -1};
};
Under calloutUnder(const ViewportWidget* vp, const QPointF& at)
{
    Under u;
    const auto it = calloutUi().hits.find(vp);
    if (it == calloutUi().hits.end()) return u;
    const int selected = calloutUi().selected;
    // The selected callout's handles first (they are small), then badges and bubbles (the last drawn on top).
    for (const CalloutHit& h : it->second) {
        if (h.number != selected) continue;
        double best = 7.5;
        for (const auto& [idx, s] : h.handles)
            if (const double d = std::hypot(s.x() - at.x(), s.y() - at.y()); d < best) best = d, u = {h.number, 3, idx, {-1, -1}};
        if (u.what) return u;
    }
    for (auto h = it->second.rbegin(); h != it->second.rend(); ++h) {
        if (h->badge.contains(at)) return {h->number, 1, -100, {-1, -1}};
        if (!h->bubble.isEmpty() && h->bubble.contains(at)) return {h->number, 2, -100, {-1, -1}};
    }
    for (const CalloutHit& h : it->second) {
        if (h.number != selected) continue;
        double best = 4.5;
        for (const auto& [ab, line] : h.edges) {
            const QPointF a = line.p1(), b = line.p2(), d = b - a;
            const double len2 = d.x() * d.x() + d.y() * d.y();
            if (len2 < 1e-9) continue;
            const double t = std::clamp(((at.x() - a.x()) * d.x() + (at.y() - a.y()) * d.y()) / len2, 0.0, 1.0);
            const QPointF q = a + t * d;
            if (const double dist = std::hypot(q.x() - at.x(), q.y() - at.y()); dist < best) best = dist, u = {h.number, 4, -100, ab};
        }
    }
    return u;
}
}  // namespace

bool MainWindow::calloutMouse(ViewportWidget* vp, QMouseEvent* e, int phase)
{
    CalloutUi& ui = calloutUi();
    if (!ui.shown || m_doc.callouts().items.empty()) {
        if (ui.hover || ui.selected) ui.hover = ui.selected = 0;
        return false;
    }
    const QPointF at = e->position();
    auto redraw = [this] {
        for (auto* v : m_viewports) v->update();
        syncCalloutsPanel();  // card 39I2: the panel shows the one picked
    };
    // ---- a drag going on
    if (g_drag.kind != CalloutDrag::Kind::None && g_drag.vp == vp && (phase == 1 || phase == 2)) {
        const dn::Callout* c = m_doc.callouts().find(g_drag.number);
        if (!c) {
            g_drag = {};
            ui.dragging = false;
            return true;
        }
        const bool far = std::hypot(at.x() - g_drag.start.x(), at.y() - g_drag.start.y()) > 3;
        g_drag.moved = g_drag.moved || far;
        if (g_drag.kind == CalloutDrag::Kind::Bubble) {
            if (g_drag.moved) ui.dragBubble = QPointF(c->bubbleDx, c->bubbleDy) + (at - g_drag.start);
            if (phase == 2) {
                if (g_drag.moved && ui.dragBubble) {
                    dn::CalloutSet set = m_doc.callouts();
                    set.find(g_drag.number)->bubbleDx = ui.dragBubble->x();
                    set.find(g_drag.number)->bubbleDy = ui.dragBubble->y();
                    m_doc.changeCallouts(set, "Callout bubble moved");
                }
                ui.dragBubble.reset();
                ui.dragging = false;
                g_drag = {};
            }
            redraw();
            return true;
        }
        if (g_drag.kind == CalloutDrag::Kind::Box) {
            ui.pointBox = QRectF(g_drag.start, at);
            if (phase == 2) {
                const QRectF r = ui.pointBox->normalized();
                if (!g_drag.shift) ui.points.clear();
                for (const CalloutHit& h : ui.hits[vp])
                    if (h.number == ui.selected)
                        for (const auto& [idx, s] : h.handles)
                            if (r.contains(s)) ui.points.insert(idx);
                ui.pointBox.reset();
                g_drag = {};
            }
            redraw();
            return true;
        }
        // Points: where the grabbed point goes (a snap; else across the construction plane; Shift: along its axes).
        ON_3dVector d = vp->screenToCPlane(at) - vp->screenToCPlane(g_drag.start);
        const dn::SnapResult snap = dn::findSnap(m_doc, vp->projector(), ON_2dPoint(at.x(), at.y()), snapSettings(vp));
        const bool snapped = snap && snap.point.DistanceTo(g_drag.grab) > m_doc.absoluteTolerance();
        if (snapped) d = snap.point - g_drag.grab;
        else if (e->modifiers() & Qt::ShiftModifier) d = dn::orthoPoint(g_drag.grab, g_drag.grab + d, vp->cplane()) - g_drag.grab;
        if (d.Length() > 1e-12) g_drag.lastMove = d;
        bool ok = false;
        const double typed = g_drag.typed.toDouble(&ok);
        if (ok && g_drag.lastMove.Length() > 1e-12) {
            ON_3dVector u = g_drag.lastMove;
            u.Unitize();
            d = u * typed;
            if (g_drag.handle == -2) d = ON_3dVector::ZeroVector, ui.dragRegion = g_drag.from, ui.dragRegion->radius = std::abs(typed);
        }
        if (!(ok && g_drag.handle == -2)) ui.dragRegion = moved(g_drag.from, ui.points, g_drag.handle, g_drag.grab, d);
        for (auto* v : m_viewports) v->setSnapMarker(g_drag.grab + d, v == vp && snapped ? QString::fromLatin1(dn::snapName(snap.kind)) : QString());
        ui.readout = sizeText(m_doc, *ui.dragRegion);
        if (g_drag.handle != -2 && d.Length() > 0) ui.readout += "   moved " + dn::lengthText(m_doc, d.Length());
        if (!g_drag.typed.isEmpty()) ui.readout += "   [" + g_drag.typed.toStdString() + "]";
        ui.readoutAt = at;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (phase == 2 || now - g_drag.liveAt > 120) {
            ui.live = dn::regionContents(m_doc, *ui.dragRegion);
            g_drag.liveAt = now;
        }
        if (phase == 2) {
            const dn::CalloutRegion result = *ui.dragRegion;
            ui.dragging = false;
            ui.dragRegion.reset();
            ui.live.clear();
            ui.readout.clear();
            for (auto* v : m_viewports) v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
            if (g_drag.moved || !g_drag.typed.isEmpty()) {
                dn::CalloutSet set = m_doc.callouts();
                dn::Callout* sc = set.find(g_drag.number);
                sc->region = result;
                if (result.shape == dn::CalloutRegion::Shape::Sphere) sc->anchor = result.centre;
                m_doc.changeCallouts(set, "Callout region");
                if (result.shape == dn::CalloutRegion::Shape::Polyhedron && dn::polyhedronFolded(result.poly))
                    say(qtr("Callout %1: its region folds through itself; move its points apart.", g_drag.number));
            }
            g_drag = {};
        }
        redraw();
        return true;
    }
    // A command running takes its clicks (hovering still shows the scope).
    const Under u = calloutUnder(vp, at);
    if (phase == 1) {
        if (e->buttons() != Qt::NoButton) return false;
        const int hover = u.what ? u.number : 0;
        const int handle = u.what == 3 ? u.handle : -100;
        if (hover != ui.hover || handle != ui.hoverHandle) {
            ui.hover = hover;
            ui.hoverHandle = handle;
            vp->setCursor(u.what == 1 || u.what == 2 ? Qt::PointingHandCursor : u.what == 3 ? Qt::SizeAllCursor : Qt::ArrowCursor);
            redraw();
        }
        return false;
    }
    if (m_runner.active() && !(phase == 0 && e->button() == Qt::RightButton && u.what)) return false;
    if (phase == 0 && e->button() == Qt::RightButton) {
        if (u.what == 1 || u.what == 2) {
            showCalloutMenu(vp, u.number, e->globalPosition().toPoint());
            return true;
        }
        return false;
    }
    if (phase == 3) {
        if (u.what == 1 || u.what == 2) {
            editCalloutText(vp, u.number);
            return true;
        }
        if (u.what == 4) {  // a point put in the middle of a polyhedron's edge
            dn::CalloutSet set = m_doc.callouts();
            dn::Callout* c = set.find(u.number);
            int added = -1;
            if (c && c->region.shape == dn::CalloutRegion::Shape::Polyhedron && dn::polyhedronInsertPoint(c->region.poly, u.edge.first, u.edge.second, &added)) {
                m_doc.changeCallouts(set, "Callout point added");
                ui.points = {added};
                redraw();
            } else if (c && c->region.shape == dn::CalloutRegion::Shape::Cage) {
                say(qtr("A cage region keeps its lattice of points: move them, or make it with more Points."));
            }
            return true;
        }
        return false;
    }
    if (phase != 0 || e->button() != Qt::LeftButton) return false;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    if (u.what == 3 || u.what == 4) {
        const dn::Callout* c = m_doc.callouts().find(u.number);
        if (!c) return false;
        if (u.what == 3) {
            if (shift) {  // Shift: the point in or out of the picked ones
                if (!ui.points.erase(u.handle)) ui.points.insert(u.handle);
                redraw();
                return true;
            }
            if (!ui.points.count(u.handle)) ui.points = {u.handle};
        } else {
            if (!shift) ui.points.clear();
            ui.points.insert(u.edge.first);
            ui.points.insert(u.edge.second);
        }
        g_drag = {};
        g_drag.kind = CalloutDrag::Kind::Points;
        g_drag.vp = vp;
        g_drag.start = at;
        g_drag.number = u.number;
        g_drag.handle = u.what == 3 ? u.handle : u.edge.first;
        g_drag.from = c->region;
        if (u.what == 3 && u.handle == -1) g_drag.grab = c->region.centre;
        else if (u.what == 3 && u.handle == -2) {
            const ON_Line ray = vp->viewRay(at);
            g_drag.grab = ray.ClosestPointTo(c->region.centre);
            ON_3dVector out = g_drag.grab - c->region.centre;
            if (out.Unitize()) g_drag.grab = c->region.centre + out * c->region.radius;
        } else if (const auto* pts = c->region.points(); pts && size_t(g_drag.handle) < pts->size()) {
            g_drag.grab = (*pts)[size_t(g_drag.handle)];
        }
        ui.dragging = true;
        ui.dragRegion = c->region;
        redraw();
        return true;
    }
    if (u.what == 1 || u.what == 2) {
        if (ui.selected != u.number) ui.points.clear();
        ui.selected = u.number;
        showCalloutsPanel();  // card 39I2: a badge clicked opens the Callouts panel on it
        g_drag = {};
        g_drag.kind = CalloutDrag::Kind::Bubble;
        g_drag.vp = vp;
        g_drag.start = at;
        g_drag.number = u.number;
        ui.dragging = true;
        redraw();
        return true;
    }
    if (ui.selected) {
        // A window over the selected region's points, when pressed over the region; elsewhere the callout is let go.
        const dn::Callout* c = m_doc.callouts().find(ui.selected);
        QRectF area;
        for (const CalloutHit& h : ui.hits[vp])
            if (h.number == ui.selected)
                for (const auto& [idx, s] : h.handles) area = area.isNull() ? QRectF(s, QSizeF(1, 1)) : area.united(QRectF(s, QSizeF(1, 1)));
        if (c && c->region.points() && area.adjusted(-12, -12, 12, 12).contains(at)) {
            g_drag = {};
            g_drag.kind = CalloutDrag::Kind::Box;
            g_drag.vp = vp;
            g_drag.start = at;
            g_drag.shift = shift;
            g_drag.number = ui.selected;
            ui.boxIn = vp;
            ui.pointBox = QRectF(at, at);
            return true;
        }
        ui.selected = 0;
        ui.points.clear();
        redraw();
    }
    return false;
}

bool MainWindow::calloutKey(QKeyEvent* e)
{
    CalloutUi& ui = calloutUi();
    if (g_drag.kind == CalloutDrag::Kind::Points) {
        const QString t = e->text();
        if (e->key() == Qt::Key_Escape) {  // put it back
            ui.dragging = false;
            ui.dragRegion.reset();
            ui.live.clear();
            ui.readout.clear();
            for (auto* v : m_viewports) v->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
            g_drag = {};
            for (auto* v : m_viewports) v->update();
            return true;
        }
        if (e->key() == Qt::Key_Backspace && !g_drag.typed.isEmpty()) {
            g_drag.typed.chop(1);
            return true;
        }
        if (!t.isEmpty() && (t.at(0).isDigit() || t == u"." || (t == u"-" && g_drag.typed.isEmpty()))) {
            g_drag.typed += t;
            ui.readout = "[" + g_drag.typed.toStdString() + "]";
            for (auto* v : m_viewports) v->update();
            return true;
        }
        return true;  // nothing else while dragging
    }
    if (g_field && g_field->hasFocus()) return false;
    if (!ui.selected || m_runner.active()) return false;
    if (e->key() == Qt::Key_Escape) {
        ui.selected = 0;
        ui.points.clear();
        for (auto* v : m_viewports) v->update();
        syncCalloutsPanel();
        return false;  // Escape also does what it does anyway
    }
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && !ui.points.empty()) {
        QWidget* focus = QApplication::focusWidget();
        if (auto* line = qobject_cast<QLineEdit*>(focus); line && !line->text().isEmpty()) return false;
        dn::CalloutSet set = m_doc.callouts();
        dn::Callout* c = set.find(ui.selected);
        if (!c || c->region.shape != dn::CalloutRegion::Shape::Polyhedron) {
            if (c && c->region.shape == dn::CalloutRegion::Shape::Cage) say(qtr("A cage region keeps its lattice of points: move them instead."));
            return c != nullptr;
        }
        std::vector<int> order(ui.points.begin(), ui.points.end());
        std::sort(order.rbegin(), order.rend());  // highest first: the others keep their numbers
        int taken = 0;
        for (int k : order)
            if (dn::polyhedronDeletePoint(c->region.poly, k)) ++taken;
        if (!taken) {
            say(qtr("That point cannot be taken away: the region would not stay closed."));
            return true;
        }
        m_doc.changeCallouts(set, "Callout point deleted");
        ui.points.clear();
        for (auto* v : m_viewports) v->update();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the right-click menu and the text

void MainWindow::showCalloutMenu(ViewportWidget* vp, int number, const QPoint& global)
{
    const dn::Callout* c = m_doc.callouts().find(number);
    if (!c) return;
    QMenu menu(this);
    auto change = [this, number](const char* step, const std::function<void(dn::Callout&)>& f) {
        dn::CalloutSet set = m_doc.callouts();
        if (dn::Callout* sc = set.find(number)) {
            f(*sc);
            m_doc.changeCallouts(set, step);
        }
        for (auto* v : m_viewports) v->update();
    };
    QMenu* kinds = menu.addMenu(qtr("Kind"));
    const std::pair<dn::CalloutKind, QString> all[] = {{dn::CalloutKind::Change, qtr("Change")}, {dn::CalloutKind::Keep, qtr("Keep")}, {dn::CalloutKind::Ask, qtr("Ask")}};
    for (const auto& [k, label] : all) {
        QAction* a = kinds->addAction(label);
        a->setCheckable(true);
        a->setChecked(c->kind == k);
        const dn::CalloutKind kind = k;
        connect(a, &QAction::triggered, this, [change, kind] { change("Callout kind", [kind](dn::Callout& x) { x.kind = kind; }); });
    }
    menu.addAction(c->done ? qtr("Reopen") : qtr("Mark Done"), this, [change, done = !c->done] { change("Callout done", [done](dn::Callout& x) { x.done = done; }); });
    menu.addAction(qtr("Edit Text..."), this, [this, vp, number] { editCalloutText(vp, number); });
    if (c->scope == dn::CalloutScope::Region) {
        menu.addAction(qtr("Edit Region"), this, [this, number] { selectCallout(number, false); });
        if (c->region.shape == dn::CalloutRegion::Shape::Sphere)
            menu.addAction(qtr("Convert to Points"), this, [change] {
                change("Callout region to points", [](dn::Callout& x) {
                    x.region.poly = dn::spherePolyhedron(x.region.centre, x.region.radius);
                    x.region.shape = dn::CalloutRegion::Shape::Polyhedron;
                });
            });
    }
    menu.addAction(qtr("Select Scope"), this, [this, number] {
        const QJsonObject r = mcpCalloutsRequest({{"op", "select"}, {"number", number}});
        if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
    });
    if (c->bubbleDx != 0 || c->bubbleDy != 0)
        menu.addAction(qtr("Bubble Back in Place"), this, [change] { change("Callout bubble moved", [](dn::Callout& x) { x.bubbleDx = x.bubbleDy = 0; }); });
    menu.addSeparator();
    menu.addAction(qtr("Delete Callout"), this, [this, number] {
        dn::CalloutSet set = m_doc.callouts();
        set.items.erase(std::remove_if(set.items.begin(), set.items.end(), [number](const dn::Callout& x) { return x.number == number; }), set.items.end());
        m_doc.changeCallouts(set, "Callout deleted");
        if (calloutUi().selected == number) calloutUi().selected = 0;
        for (auto* v : m_viewports) v->update();
        syncCalloutsPanel();
    });
    menu.exec(global);
}

void MainWindow::editCalloutText(ViewportWidget* vp, int number)
{
    const dn::Callout* c = m_doc.callouts().find(number);
    if (!c || !vp) return;
    if (g_field) g_field->deleteLater();
    QRectF place;
    for (const CalloutHit& h : calloutUi().hits[vp])
        if (h.number == number) place = h.bubble.isEmpty() ? h.badge : h.bubble;
    auto* field = new QLineEdit(vp);
    g_field = field;
    field->setText(QString::fromStdString(c->text));
    field->setPlaceholderText(qtr("What to change, keep or ask"));
    field->setFrame(false);
    field->setStyleSheet(QStringLiteral("QLineEdit { background: rgba(255,255,255,245); color: #222429; border: 1px solid %1; border-radius: 11px; padding: 2px 10px; font-size: 12px; }")
                             .arg(calloutColor(c->kind, c->done, false).name()));
    field->setGeometry(QRect(int(place.left()), int(place.center().y() - 12), std::max(260, int(place.width()) + 20), 24));
    field->show();
    field->setFocus();
    field->selectAll();
    connect(field, &QLineEdit::returnPressed, this, [this, field, number] {
        const std::string text = field->text().trimmed().toStdString();
        field->deleteLater();
        dn::CalloutSet set = m_doc.callouts();
        if (dn::Callout* sc = set.find(number); sc && sc->text != text) {
            sc->text = text;
            m_doc.changeCallouts(set, "Callout text");
        }
        for (auto* v : m_viewports) v->update();
    });
    connect(field, &QLineEdit::editingFinished, field, [field] {
        if (!field->hasFocus()) field->deleteLater();  // clicked away: given up
    });
}

void MainWindow::calloutCommandPrompt()
{
    const bool asking = m_runner.active() && m_runner.runningName() == "Callout" && m_runner.prompt().text.rfind("Callout text", 0) == 0;
    if (!asking) {
        if (g_field && g_field->property("command").toBool()) g_field->deleteLater();
        return;
    }
    if ((m_control && m_control->current()) || scriptLinesPlaying()) return;  // typed by an AI client or a script
    ViewportWidget* vp = activeViewport();
    if (!vp || (g_field && g_field->property("command").toBool())) return;
    if (g_field) g_field->deleteLater();
    QPoint at = vp->mapFromGlobal(QCursor::pos());
    if (!vp->rect().contains(at)) at = vp->rect().center();
    auto* field = new QLineEdit(vp);
    g_field = field;
    field->setProperty("command", true);
    field->setPlaceholderText(qtr("Callout text: Enter puts it, Esc gives it up"));
    // Card 39I2: the same text as the Callouts panel's, both ways.
    if (m_calloutsPanel) {
        field->setText(m_calloutsPanel->draft().simplified());
        connect(field, &QLineEdit::textEdited, this, [this](const QString& t) {
            if (m_calloutsPanel) m_calloutsPanel->setDraft(t);
        });
    }
    field->setFrame(false);
    field->setStyleSheet(QStringLiteral("QLineEdit { background: rgba(255,255,255,245); color: #222429; border: 1px solid #F26B1D; border-radius: 11px; padding: 2px 10px; font-size: 12px; }"));
    field->setGeometry(QRect(std::min(at.x() + 26, vp->width() - 290), std::max(4, at.y() - 48), 280, 24));
    field->show();
    if (!m_calloutsPanel || !m_calloutsPanel->draftFocused()) field->setFocus();  // typing in the panel goes on there
    connect(field, &QLineEdit::returnPressed, this, [this, field] {
        const QString text = field->text().trimmed();
        field->setProperty("command", false);
        field->deleteLater();
        if (m_runner.active() && m_runner.runningName() == "Callout") m_runner.typed(text.toStdString());
    });
    auto* esc = new CalloutKeys(this);
    esc->handle = [this, field](QKeyEvent* e) {
        if (e->key() != Qt::Key_Escape || !field->hasFocus()) return false;
        field->setProperty("command", false);
        field->deleteLater();
        if (m_runner.active() && m_runner.runningName() == "Callout") m_runner.input(dn::Input::escape());
        return true;
    };
    field->installEventFilter(esc);
    connect(field, &QObject::destroyed, esc, &QObject::deleteLater);
}

// ---------------------------------------------------------------- MCP: callouts

QJsonObject MainWindow::mcpCalloutsRequest(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    const bool ai = req.value(QStringLiteral("via")).toString() == u"mcp";
    const int number = req.value(QStringLiteral("number")).toInt();
    auto redraw = [this] {
        for (auto* v : m_viewports) v->update();
    };
    if (op == u"list") {
        QJsonArray list;
        for (const dn::Callout& c : m_doc.callouts().items) list.append(fromCore(dn::calloutInfo(m_doc, c)));
        return {{"ok", true}, {"callouts", list}, {"open", m_doc.callouts().openCount()}, {"shown", calloutUi().shown}};
    }
    // A region given in any of its forms; nothing (and no error) when none is given.
    auto regionGiven = [&](dn::CalloutRegion& out, QString& why) {
        for (const char* key : {"sphere", "box", "cage", "polyhedron"}) {
            if (!req.contains(QLatin1String(key))) continue;
            std::string w;
            const auto r = dn::regionFromJson(key, toCore(req.value(QLatin1String(key))), &w);
            if (!r) {
                why = QStringLiteral("callouts: %1: %2.").arg(QLatin1String(key), QString::fromStdString(w));
                return false;
            }
            out = *r;
            return true;
        }
        return false;
    };
    auto kindGiven = [&](dn::CalloutKind fallback, QString& why) -> std::optional<dn::CalloutKind> {
        if (!req.contains(QStringLiteral("kind"))) return fallback;
        if (const auto k = dn::calloutKindFrom(req.value(QStringLiteral("kind")).toString().toStdString())) return *k;
        why = QStringLiteral("callouts: kind is change, keep or ask.");
        return std::nullopt;
    };
    if (op == u"add") {
        QString why;
        const auto kind = kindGiven(dn::CalloutKind::Ask, why);
        if (!kind) return calloutFail(why);
        dn::Callout c;
        c.kind = *kind;
        c.author = ai ? "ai" : "user";
        c.text = req.value(QStringLiteral("text")).toString().toStdString();
        dn::CalloutRegion region;
        const bool hasRegion = regionGiven(region, why);
        if (!why.isEmpty()) return calloutFail(why);
        const auto at = pointOf(req.value(QStringLiteral("at")));
        if (req.contains(QStringLiteral("at")) && !at) return calloutFail(QStringLiteral("callouts: at is [x, y, z]."));
        if (hasRegion) {
            c.scope = dn::CalloutScope::Region;
            c.region = region;
            c.anchor = at ? *at
                          : region.shape == dn::CalloutRegion::Shape::Sphere ? region.centre
                          : region.shape == dn::CalloutRegion::Shape::Cage   ? dn::regionBox(region).Center()
                                                                             : dn::polyhedronCentre(region.poly);
        } else if (req.value(QStringLiteral("part")).isObject() || req.contains(QStringLiteral("id"))) {
            const QJsonObject part = req.value(QStringLiteral("part")).isObject() ? req.value(QStringLiteral("part")).toObject() : req;
            const dn::ObjectId id = dn::ObjectId(part.value(QStringLiteral("id")).toDouble());
            const dn::Object* o = m_doc.find(id);
            if (!o) return calloutFail(QStringLiteral("callouts: no object with id %1 (get_scene lists them).").arg(qint64(id)));
            c.object = id;
            c.objectUuid = o->uuid;
            c.scope = dn::CalloutScope::Object;
            std::vector<int> idx;
            // Card CALL-SUBD: a SubD's parts also by their lasting names ("face@12", "edge@40", "vertex@7").
            const auto* subd = ON_SubD::Cast(o->geometry.get());
            QString nameWhy;
            auto indexOf = [&](const QJsonValue& v, int kind) {
                if (!v.isString()) return v.toInt(-1);
                if (!subd) {
                    bool ok = false;
                    const int i = v.toString().toInt(&ok);
                    if (!ok) nameWhy = QStringLiteral("callouts: parts are given by index here (names like face@12 are a SubD's).");
                    return ok ? i : -1;
                }
                std::string why;
                const auto i = dn::resolveSubDPart(*subd, kind, v.toString().toStdString(), why);
                if (!i) nameWhy = QStringLiteral("callouts: ") + QString::fromStdString(why);
                return i ? *i : -1;
            };
            for (const auto& [one, many, scope, kind] : {std::tuple{"face", "faces", dn::CalloutScope::Faces, 2}, std::tuple{"edge", "edges", dn::CalloutScope::Edges, 1},
                                                         std::tuple{"vertex", "vertices", dn::CalloutScope::Vertices, 0}}) {
                if (part.contains(QLatin1String(one))) idx.push_back(indexOf(part.value(QLatin1String(one)), kind)), c.scope = scope;
                if (part.value(QLatin1String(many)).isArray()) {
                    for (const auto& v : part.value(QLatin1String(many)).toArray()) idx.push_back(indexOf(v, kind));
                    c.scope = scope;
                }
            }
            if (!nameWhy.isEmpty()) return calloutFail(nameWhy);
            for (int i : idx) {
                dn::CalloutPart p = dn::calloutPartOf(m_doc, id, c.scope, i);
                c.parts.push_back(p);
            }
            if (c.scope != dn::CalloutScope::Object) {
                dn::Callout probe = c;
                const dn::ResolvedScope r = dn::resolveScope(m_doc, probe);
                if (!r.missing.empty() || r.indices.size() != idx.size())
                    return calloutFail(QStringLiteral("callouts: a %1 index is out of range for object %2 (list_faces / list_edges / list_vertices give them).")
                                           .arg(QString::fromLatin1(dn::calloutScopeName(c.scope)))
                                           .arg(qint64(id)));
            }
            // The anchor: given, or the part's middle, or the object's box middle.
            ON_3dPoint anchor = dn::objectBox(m_doc, *o).Center();
            // A polysurface's, a SubD's (where it shows) or a mesh's part (card CALL-SUBD: core/Callouts.h).
            if (!idx.empty() && c.scope != dn::CalloutScope::Object)
                if (const ON_3dPoint q = dn::calloutPartPoint(m_doc, id, c.scope, idx.front()); q.IsValid()) anchor = q;
            c.anchor = at ? *at : anchor;
        } else if (at) {
            c.anchor = *at;
            c.scope = dn::CalloutScope::None;
        } else {
            return calloutFail(QStringLiteral("callouts add: give at=[x,y,z], part={\"id\":3,\"face\":5} (or edge, vertex, faces ...), id= (a whole object), "
                                              "or a region: sphere={\"centre\",\"radius\"}, box={\"min\",\"max\"}, cage={...} or polyhedron={\"points\",\"faces\"}."));
        }
        if (ViewportWidget* vp = activeViewport()) c.eye = vp->cameraLocation(), c.target = vp->targetPoint();
        dn::CalloutSet set = m_doc.callouts();
        c.number = set.takeNumber();
        set.items.push_back(c);
        m_doc.changeCallouts(set, ai ? "[AI] callouts add" : "callouts add");
        if (ai) say(QStringLiteral("[AI] callouts add %1 (%2)").arg(c.number).arg(QString::fromLatin1(dn::calloutKindName(c.kind))));  // i18n: as is (the channel's own lines are English)
        redraw();
        return {{"ok", true}, {"number", c.number}, {"callout", fromCore(dn::calloutInfo(m_doc, *m_doc.callouts().find(c.number)))}};
    }
    // The control channel's own (tests and pictures): which callout shows as selected / hovered, and its picked points.
    if (op == u"highlight" && !ai) {
        CalloutUi& ui = calloutUi();
        ui.selected = req.value(QStringLiteral("select")).toInt();
        ui.hover = req.value(QStringLiteral("hover")).toInt();
        ui.points.clear();
        for (const auto& v : req.value(QStringLiteral("points")).toArray()) ui.points.insert(v.toInt());
        if (req.contains(QStringLiteral("shown"))) {
            if (g_showCallouts) g_showCallouts->setChecked(req.value(QStringLiteral("shown")).toBool());
            ui.shown = req.value(QStringLiteral("shown")).toBool();
        }
        updateCalloutStatus();
        redraw();
        syncCalloutsPanel();
        return {{"ok", true}, {"selected", ui.selected}, {"points", int(ui.points.size())}};
    }
    // Card 39I2, the control channel's own (tests and pictures): the Callouts panel shown, its text or reply typed, its
    // filters set, and what it shows (its parts, the list, the conversation, where each control is in the window).
    if (op == u"panel" && !ai) {
        if (!m_calloutsPanel) return calloutFail(QStringLiteral("No Callouts panel."));
        if (req.value(QStringLiteral("show")).toBool()) showCalloutsPanel();
        if (req.contains(QStringLiteral("draft"))) {
            m_calloutsPanel->setDraft(req.value(QStringLiteral("draft")).toString());
            if (g_field && g_field->property("command").toBool()) g_field->setText(req.value(QStringLiteral("draft")).toString());
        }
        if (req.contains(QStringLiteral("reply_text"))) m_calloutsPanel->setReplyText(req.value(QStringLiteral("reply_text")).toString());
        if (req.contains(QStringLiteral("sel_text"))) m_calloutsPanel->setSelectedText(req.value(QStringLiteral("sel_text")).toString());
        if (req.value(QStringLiteral("filter")).isArray()) {
            const QJsonArray f = req.value(QStringLiteral("filter")).toArray();
            m_calloutsPanel->setFilter(f.at(0).toInt(), f.at(1).toInt(7));
        }
        QApplication::processEvents();
        QJsonObject o = m_calloutsPanel->state(this);
        o["ok"] = true;
        o["current"] = m_panels && m_panels->currentWidget() == m_calloutsPanel;
        o["field"] = g_field && g_field->property("command").toBool() ? QJsonValue(g_field->text()) : QJsonValue();
        o["ui_selected"] = calloutUi().selected;
        return o;
    }
    if (op == u"select") {
        const dn::Callout* c = m_doc.callouts().find(number);
        if (!c) return calloutFail(QStringLiteral("No callout %1 (callouts list gives their numbers).").arg(number));
        clearPickedParts();
        QJsonObject o{{"ok", true}, {"number", number}};
        // A mesh's and a SubD's vertices are picked on their own too (card CALL-SUBD); a polysurface's are not.
        const dn::Object* scoped = m_doc.find(c->object);
        const bool meshOrSubD = scoped && dn::hasMeshSubDParts(*scoped->geometry);
        if (c->scope == dn::CalloutScope::Faces || c->scope == dn::CalloutScope::Edges || (c->scope == dn::CalloutScope::Vertices && meshOrSubD)) {
            const dn::ResolvedScope r = dn::resolveScope(m_doc, *c);
            if (r.indices.empty()) return calloutFail(QStringLiteral("Callout %1: its parts are no longer there.").arg(number));
            QJsonObject parts{{"cmd", "parts"}, {"id", qint64(c->object)}, {"mode", "set"}};
            QJsonArray idx;
            for (int i : r.indices) idx.append(i);
            parts[c->scope == dn::CalloutScope::Faces   ? QStringLiteral("faces")
                  : c->scope == dn::CalloutScope::Edges ? QStringLiteral("edges")
                                                        : QStringLiteral("vertices")] = idx;
            return mcpPartsRequest(parts, QStringLiteral("parts"));
        }
        std::vector<dn::ObjectId> ids;
        if (c->scope == dn::CalloutScope::Region) {
            for (const auto& rc : dn::regionContents(m_doc, c->region)) ids.push_back(rc.object);
        } else if (m_doc.find(c->object)) {
            ids.push_back(c->object);
        }
        if (c->scope == dn::CalloutScope::Vertices) o["note"] = QStringLiteral("A polysurface's vertices are not picked on their own: the object is selected.");
        m_doc.setSelection(ids);
        updateGumball();
        QJsonArray list;
        for (dn::ObjectId id : ids) list.append(qint64(id));
        o["selected"] = list;
        if (ids.empty()) o["note"] = QStringLiteral("Nothing is in callout %1's scope now.").arg(number);
        return o;
    }
    dn::CalloutSet set = m_doc.callouts();
    dn::Callout* c = set.find(number);
    if (!c) return calloutFail(QStringLiteral("No callout %1 (callouts list gives their numbers).").arg(number));
    if (op == u"reply") {
        const QString text = req.value(QStringLiteral("text")).toString().trimmed();
        if (text.isEmpty() && !req.contains(QStringLiteral("done"))) return calloutFail(QStringLiteral("callouts reply: give text= (and done=true when it is done)."));
        if (!text.isEmpty()) c->replies.push_back({ai ? "ai" : "user", text.toStdString()});
        if (req.contains(QStringLiteral("done"))) c->done = req.value(QStringLiteral("done")).toBool();
        m_doc.changeCallouts(set, ai ? "[AI] callouts reply" : "callouts reply");
        if (ai) say(QStringLiteral("[AI] callouts reply %1%2").arg(number).arg(c->done ? QStringLiteral(" (done)") : QString()));  // i18n: as is
        redraw();
        return {{"ok", true}, {"number", number}, {"done", c->done}, {"replies", int(c->replies.size())}};
    }
    if (op == u"delete") {
        if (ai && c->author != "ai")
            return calloutFail(QStringLiteral("Callout %1 is the user's: an AI client cannot delete it (reply with done=true when it is done).").arg(number));
        set.items.erase(std::remove_if(set.items.begin(), set.items.end(), [number](const dn::Callout& x) { return x.number == number; }), set.items.end());
        m_doc.changeCallouts(set, ai ? "[AI] callouts delete" : "callouts delete");
        if (calloutUi().selected == number) calloutUi().selected = 0;
        redraw();
        return {{"ok", true}, {"number", number}, {"deleted", true}};
    }
    if (op == u"update") {
        QString why;
        if (req.contains(QStringLiteral("text"))) {
            if (ai && c->author != "ai") return calloutFail(QStringLiteral("Callout %1's text is the user's words: reply instead.").arg(number));
            c->text = req.value(QStringLiteral("text")).toString().toStdString();
        }
        const auto kind = kindGiven(c->kind, why);
        if (!kind) return calloutFail(why);
        c->kind = *kind;
        if (req.contains(QStringLiteral("done"))) c->done = req.value(QStringLiteral("done")).toBool();
        if (const auto at = pointOf(req.value(QStringLiteral("at")))) c->anchor = *at;
        dn::CalloutRegion region;
        if (regionGiven(region, why)) {
            c->scope = dn::CalloutScope::Region;
            c->region = region;
            c->object = 0;
            c->parts.clear();
        }
        if (!why.isEmpty()) return calloutFail(why);
        if (req.value(QStringLiteral("move_points")).isArray()) {
            auto* pts = c->region.points();
            if (!pts) return calloutFail(QStringLiteral("Callout %1 has no region points to move (a sphere: update sphere=, or Convert to Points).").arg(number));
            for (const auto& v : req.value(QStringLiteral("move_points")).toArray()) {
                const QJsonObject m = v.toObject();
                const int i = m.value(QStringLiteral("index")).toInt(-1);
                const auto to = pointOf(m.value(QStringLiteral("to")));
                if (i < 0 || size_t(i) >= pts->size() || !to)
                    return calloutFail(QStringLiteral("move_points: each is {\"index\": 0..%1, \"to\": [x, y, z]}.").arg(int(pts->size()) - 1));
                (*pts)[size_t(i)] = *to;
            }
        }
        if (req.value(QStringLiteral("to_points")).toBool() && c->region.shape == dn::CalloutRegion::Shape::Sphere) {
            c->region.poly = dn::spherePolyhedron(c->region.centre, c->region.radius);
            c->region.shape = dn::CalloutRegion::Shape::Polyhedron;
        }
        m_doc.changeCallouts(set, ai ? "[AI] callouts update" : "callouts update");
        redraw();
        return {{"ok", true}, {"number", number}, {"callout", fromCore(dn::calloutInfo(m_doc, *m_doc.callouts().find(number)))}};
    }
    return calloutFail(QStringLiteral("callouts: op is list, add, update, reply, delete or select."));
}

// ---------------------------------------------------------------- the Callouts panel (card 39I2, callout.md §9)

namespace {
// The Callout command's step in the interface's language: the prompt's own words (CalloutCommand.cpp).
QString calloutHint(const std::string& t)
{
    if (t == "Click the face the callout is about") return qtr("Click the face the callout is about");
    if (t == "Click the edge the callout is about") return qtr("Click the edge the callout is about");
    if (t == "Click near the corner the callout is about") return qtr("Click near the corner the callout is about");
    if (t == "Click the object the callout is about") return qtr("Click the object the callout is about");
    if (t == "Centre of the sphere") return qtr("Centre of the sphere");
    if (t == "First corner of the box, on a face (its plane)") return qtr("First corner of the box, on a face (its plane)");
    if (t == "First corner of the box, on the construction plane") return qtr("First corner of the box, on the construction plane");
    if (t == "First point of the outline, on a face (its plane)") return qtr("First point of the outline, on a face (its plane)");
    if (t == "First point of the outline, on the construction plane") return qtr("First point of the outline, on the construction plane");
    if (t == "Click a closed object: the region takes its shape") return qtr("Click a closed object: the region takes its shape");
    if (t == "More parts (Shift+click adds, Ctrl+click takes away). Press Enter for the text")
        return qtr("More parts (Shift+click adds, Ctrl+click takes away). Press Enter for the text");
    if (t == "Radius of the sphere") return qtr("Radius of the sphere");
    if (t == "Other corner of the box's base") return qtr("Other corner of the box's base");
    if (t == "Height") return qtr("Height");
    if (t == "Next point of the outline. Press Enter when done") return qtr("Next point of the outline. Press Enter when done");
    if (t == "Callout text (Enter: none)") return qtr("Callout text (Enter: none)");
    return QString::fromStdString(t);
}
}  // namespace

void MainWindow::addCalloutsPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    CalloutsPanel::Hooks h;
    auto redraw = [this] {
        for (auto* v : m_viewports) v->update();
    };
    auto change = [this, redraw](int number, const char* step, const std::function<void(dn::Callout&)>& f) {
        dn::CalloutSet set = m_doc.callouts();
        if (dn::Callout* sc = set.find(number)) {
            f(*sc);
            m_doc.changeCallouts(set, step);
        }
        redraw();
    };
    h.startNew = [this] {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_runner.start("Callout", "");
        if (ViewportWidget* vp = activeViewport()) vp->setFocus();
    };
    auto calloutRunning = [this] { return m_runner.active() && m_runner.runningName() == "Callout"; };
    h.option = [this, calloutRunning](const QString& text) {
        if (calloutRunning()) m_runner.typed(text.toStdString());
    };
    h.finish = [this, calloutRunning](const QString& text) {
        if (!calloutRunning()) return;
        if (m_runner.prompt().text.rfind("Callout text", 0) != 0) m_runner.input(dn::Input::enter());  // the parts picked: on to the text
        if (!calloutRunning() || m_runner.prompt().text.rfind("Callout text", 0) != 0) return;
        if (text.isEmpty()) m_runner.input(dn::Input::enter());
        else m_runner.input(dn::Input::typed(text.toStdString()));
    };
    h.cancel = [this, calloutRunning] {
        if (calloutRunning()) m_runner.input(dn::Input::escape());
    };
    h.draftEdited = [](const QString& text) {
        if (g_field && g_field->property("command").toBool() && g_field->text() != text) {
            QSignalBlocker block(g_field);
            g_field->setText(QString(text).replace(u'\n', u' '));
        }
    };
    h.select = [this](int number, bool turn) { selectCallout(number, turn); };
    h.change = change;
    h.editRegion = [this](int number) {
        calloutUi().selected = number;
        calloutUi().points.clear();
        for (auto* v : m_viewports) v->update();
        say(qtr("Callout %1: drag its region's points in the view (Shift+click picks more, a window over them picks several).", number));
    };
    h.toPoints = [change](int number) {
        change(number, "Callout region to points", [](dn::Callout& x) {
            if (x.region.shape != dn::CalloutRegion::Shape::Sphere) return;
            x.region.poly = dn::spherePolyhedron(x.region.centre, x.region.radius);
            x.region.shape = dn::CalloutRegion::Shape::Polyhedron;
        });
    };
    h.selectScope = [this](int number) {
        const QJsonObject r = mcpCalloutsRequest({{"op", "select"}, {"number", number}});
        if (!r.value(QStringLiteral("ok")).toBool()) say(r.value(QStringLiteral("error")).toString());
    };
    h.bubbleBack = [change](int number) { change(number, "Callout bubble moved", [](dn::Callout& x) { x.bubbleDx = x.bubbleDy = 0; }); };
    h.remove = [this, redraw](int number) {
        dn::CalloutSet set = m_doc.callouts();
        set.items.erase(std::remove_if(set.items.begin(), set.items.end(), [number](const dn::Callout& x) { return x.number == number; }), set.items.end());
        m_doc.changeCallouts(set, "Callout deleted");
        if (calloutUi().selected == number) calloutUi().selected = 0, calloutUi().points.clear();
        redraw();
        syncCalloutsPanel();
    };
    h.reply = [this](int number, const QString& text) { mcpCalloutsRequest({{"op", "reply"}, {"number", number}, {"text", text}}); };
    h.setShown = [this](bool on) {
        if (g_showCallouts) g_showCallouts->setChecked(on);  // its toggled() does the rest
        else calloutUi().shown = on;
        syncCalloutsPanel();
    };
    h.deleteDone = [this] { deleteDoneCallouts(); };
    h.sendToAi = [this] {
        const int open = m_doc.callouts().openCount();
        if (open == 0) return qtr("No open callouts to send.");
        QGuiApplication::clipboard()->setText(
            qtr("There are %1 open callouts in Sophicfire. Read them with the callouts tool (op=list) and work on each: a change one, change what "
                "it points at as it says; a keep one, leave its scope as it is; an ask one, answer it. When one is done, callouts op=reply "
                "number=N done=true text=what you did.", QString::number(open)));
        say(qtr("Callouts: the request for the AI copied (%1 open).", QString::number(open)));
        return qtr("Copied: paste it into your AI client (Claude). It reads the %1 open callouts and replies on each when done.", QString::number(open));
    };
    m_calloutsPanel = new CalloutsPanel(m_doc, h, stack);
    stack->addWidget(m_calloutsPanel);
    const QString art = QStringLiteral("panel.callouts");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Callouts"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Callouts"), false),
                                  qtr("Callouts"));
    a->setToolTip(qtr("Callouts: new, the selected one and all of them (what to change, keep or ask)"));
    a->setCheckable(true);
    group->addAction(a);
    m_calloutsPanelAction = a;
    connect(a, &QAction::triggered, this, [this] { showCalloutsPanel(); });
}

void MainWindow::showCalloutsPanel()
{
    if (!m_panels || !m_calloutsPanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_calloutsPanel);
    if (m_calloutsPanelAction) m_calloutsPanelAction->setChecked(true);
    m_calloutsPanel->refresh();
}

void MainWindow::syncCalloutsPanel()
{
    if (!m_calloutsPanel) return;
    static CalloutsPanel::Command last;  // the options the prompt no longer lists (after the first click)
    CalloutsPanel::Command c = last;
    if (m_runner.active() && m_runner.runningName() == "Callout") {
        const dn::Prompt& p = m_runner.prompt();
        c.running = true;
        c.hint = calloutHint(p.text);
        c.scopeOpen = false;
        for (const dn::OptionState& o : p.options) {
            if (o.name == "Kind") c.kind = dn::calloutKindFrom(o.value).value_or(c.kind);
            if (o.name == "Scope") c.scope = QString::fromStdString(o.value), c.scopeOpen = true;
            if (o.name == "Points") std::sscanf(o.value.c_str(), "%d,%d,%d", &c.points[0], &c.points[1], &c.points[2]);
            if (o.name == "Degree") c.degree = o.value == "3" ? 3 : 1;
            if (o.name == "Align") c.alignFace = o.value == "Face";
        }
        c.canFinish = p.text.rfind("More parts", 0) == 0 || p.text.rfind("Callout text", 0) == 0;
        const bool started = !m_calloutsPanel->command().running;
        last = c;
        m_calloutsPanel->setCommand(c);
        if (started) showCalloutsPanel();  // the Callout button, the command typed: the panel opens on this page
    } else {
        c.running = false;
        m_calloutsPanel->setCommand(c);
    }
    const CalloutUi& ui = calloutUi();
    m_calloutsPanel->setShown(ui.shown);
    m_calloutsPanel->setSelected(m_doc.callouts().find(ui.selected) ? ui.selected : 0);
    m_calloutsPanel->refresh();
}

void MainWindow::selectCallout(int number, bool turnView)
{
    CalloutUi& ui = calloutUi();
    if (number && !ui.shown && g_showCallouts) g_showCallouts->setChecked(true);  // picked from the list: shown again
    if (ui.selected != number) ui.points.clear();
    ui.selected = m_doc.callouts().find(number) ? number : 0;
    for (auto* v : m_viewports) v->update();
    syncCalloutsPanel();
    if (turnView && ui.selected) turnViewToCallout(ui.selected);
}

// The active view turned to a callout: its point and scope in the middle and in the frame, the zoom changed only as far
// as needed; looking the way it was made when the model hides its point from where the view looks now.
void MainWindow::turnViewToCallout(int number)
{
    const dn::Callout* c = m_doc.callouts().find(number);
    ViewportWidget* vp = activeViewport();
    if (!c || !vp) return;
    ON_BoundingBox box;
    box.Set(c->anchor, false);
    if (c->scope == dn::CalloutScope::Region) {
        box.Union(dn::regionBox(c->region));
    } else if (const dn::Object* o = c->object ? m_doc.find(c->object) : nullptr) {
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
        if (!b)
            if (const auto* ex = ON_Extrusion::Cast(o->geometry.get())) holder.reset(ex->BrepForm()), b = holder.get();
        const dn::ResolvedScope r = dn::resolveScope(m_doc, *c);
        bool parts = false;
        if (b && c->scope == dn::CalloutScope::Faces)
            for (int i : r.indices)
                if (i >= 0 && i < b->m_F.Count()) box.Union(b->m_F[i].BoundingBox()), parts = true;
        if (b && c->scope == dn::CalloutScope::Edges)
            for (int i : r.indices)
                if (i >= 0 && i < b->m_E.Count()) box.Union(b->m_E[i].BoundingBox()), parts = true;
        if (!parts && c->scope != dn::CalloutScope::Vertices) box.Union(dn::objectBox(m_doc, *o));
    }
    if (!box.IsValid()) return;
    const ON_3dPoint centre = box.Center();
    double radius = std::max(0.5 * box.Diagonal().Length(), 10 * m_doc.absoluteTolerance() + 1e-6);
    ON_3dmView v = vp->namedView();
    ON_Viewport& view = v.m_vp;
    // A point, or a small scope: framed as if a tenth of the view across (the zoom stays as it is).
    if (view.IsPerspectiveProjection()) radius = std::max(radius, 0.1 * view.CameraLocation().DistanceTo(view.TargetPoint()));
    if (view.IsPerspectiveProjection()) {
        ON_3dVector dir = view.CameraDirection();
        if (vp->hiddenFromView(c->anchor) && c->eye.IsValid() && c->target.IsValid() && (c->target - c->eye).Length() > 1e-9)
            dir = c->target - c->eye;  // hidden from here: the way it was looked at when it was made
        dir.Unitize();
        const double now = view.CameraLocation().DistanceTo(view.TargetPoint());
        double halfDiag = 0, halfV = 0, halfH = 0;
        view.GetCameraAngle(&halfDiag, &halfV, &halfH);
        const double half = std::max(std::min(halfV, halfH), 0.05);
        const double fit = radius / std::sin(half) * 1.15;
        const double dist = std::max(fit, std::min(now > 0 ? now : fit, fit * 5));
        ON_3dVector up = view.CameraUp();
        if (std::abs(up * dir) > 0.999) up = ON_3dVector::ZAxis;
        up = up - (up * dir) * dir;
        up.Unitize();
        view.SetCameraLocation(centre - dir * dist);
        view.SetCameraDirection(dir);
        view.SetCameraUp(up);
        view.SetTargetPoint(centre);
    } else {
        const ON_3dVector shift = centre - view.TargetPoint();
        view.SetCameraLocation(view.CameraLocation() + shift);
        view.SetTargetPoint(centre);
        double l, r, b, t, n, f;
        if (view.GetFrustum(&l, &r, &b, &t, &n, &f)) {
            const double half = std::min(r - l, t - b) / 2;
            if (half > 0 && radius * 1.25 > half) {
                const double k = radius * 1.25 / half;
                view.SetFrustum(l * k, r * k, b * k, t * k, n, f);
            }
        }
    }
    vp->applyNamedView(v, true);
    m_runner.setCPlane(vp->cplane());
}

void MainWindow::deleteDoneCallouts()
{
    dn::CalloutSet set = m_doc.callouts();
    const size_t before = set.items.size();
    set.items.erase(std::remove_if(set.items.begin(), set.items.end(), [](const dn::Callout& c) { return c.done; }), set.items.end());
    if (set.items.size() == before) {
        say(qtr("No callout is marked done."));
        return;
    }
    m_doc.changeCallouts(set, "Delete done callouts");
    if (!set.find(calloutUi().selected)) calloutUi().selected = 0, calloutUi().points.clear();
    say(qtr("%1 done callouts deleted.", int(before - set.items.size())));
    for (auto* v : m_viewports) v->update();
}
