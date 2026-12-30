// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cameras (docs/commands/camera_views.md): what the camera commands ask of the window (MainWindow::viewAction passes
// their ops here first), the Camera display in the other viewports, linked viewports, Turntable and WalkAbout.
#include <QApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <cmath>

#include "MainWindow.h"
#include "Language.h"
#include "ViewportWidget.h"
#include "core/CameraMath.h"
#include "core/DynamicSymmetry.h"
#include "core/Framing.h"
#include "core/GridSnap.h"
#include "core/NamedViews.h"
#include "core/ObjectInfo.h"

namespace {

// WalkAbout's keys and mouse: given to the window while walking, before anything else sees them.
class WalkFilter : public QObject {
public:
    explicit WalkFilter(std::function<bool(QObject*, QEvent*)> f, QObject* parent) : QObject(parent), m_f(std::move(f)) {}
    bool eventFilter(QObject* o, QEvent* e) override { return m_f(o, e); }

private:
    std::function<bool(QObject*, QEvent*)> m_f;
};

QList<double> numbersIn(const QString& text)
{
    QList<double> out;
    for (const QString& part : text.split(u',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = part.trimmed().toDouble(&ok);
        if (!ok) return {};
        out.append(v);
    }
    return out;
}

}  // namespace

ViewportWidget* MainWindow::perspectiveViewport() const
{
    if (auto* vp = activeViewport(); vp && vp->view() == ViewportWidget::View::Perspective) return vp;
    for (auto* v : m_viewports)
        if (v->view() == ViewportWidget::View::Perspective && v->isVisible()) return v;
    for (auto* v : m_viewports)
        if (v->view() == ViewportWidget::View::Perspective) return v;
    return nullptr;
}

std::optional<dn::CommandContext::CameraInfo> MainWindow::cameraInfo() const
{
    const ViewportWidget* vp = activeViewport();
    if (!vp) return std::nullopt;
    dn::CommandContext::CameraInfo c;
    c.perspective = vp->view() == ViewportWidget::View::Perspective;
    c.eye = vp->cameraLocation();
    c.target = c.perspective ? vp->targetPoint() : vp->viewCentre();
    c.lens = vp->lensLength();
    c.roll = vp->roll();
    c.twoPoint = vp->twoPointPerspective();
    c.locked = vp->locked();
    return c;
}

void MainWindow::connectCameraSignals(ViewportWidget* vp)
{
    connect(vp, &ViewportWidget::viewMoved, this, [this](ViewportWidget* from) {
        if (m_showCamera && from->view() == ViewportWidget::View::Perspective) updateCameraGlyphs();
        if (m_linkedViews && !m_syncing && from->view() != ViewportWidget::View::Perspective) syncParallelViews(from);
    });
    connect(vp, &ViewportWidget::cameraGripDragged, this, [this](ViewportWidget*, int which, const ON_3dPoint& to, bool done) {
        ViewportWidget* p = perspectiveViewport();
        if (!p || p->locked()) {
            if (p) say(qtr("The Perspective viewport is locked."));
            return;
        }
        const ON_3dPoint eye = which == 0 ? to : p->cameraLocation(), target = which == 1 ? to : p->targetPoint();
        if (done) p->commitView();
        p->placeCamera(eye, target, done);
        updateCameraGlyphs();
    });
    connect(vp, &ViewportWidget::lockRefused, this, [this](ViewportWidget* v) {
        // Once a second at most: a drag sends it at every step.
        static qint64 last = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - last < 1000) return;
        last = now;
        say(qtr("%1 is locked: unlock it from its title menu, or with LockViewport.", v->title()));
    });
    connect(vp, &ViewportWidget::lockToggled, this, [this](ViewportWidget* v, bool locked) {
        say(locked ? qtr("%1 locked.", v->title()) : qtr("%1 unlocked.", v->title()));
    });
}

void MainWindow::updateCameraGlyphs()
{
    ViewportWidget* p = perspectiveViewport();
    ViewportWidget::CameraGlyph g;
    g.shown = m_showCamera && p;
    if (g.shown) {
        g.eye = p->cameraLocation();
        g.target = p->targetPoint();
        ON_3dVector fwd = g.target - g.eye;
        const double depth = fwd.Length();
        fwd.Unitize();
        const QPointF corners[4] = {QPointF(0, 0), QPointF(p->width(), 0), QPointF(p->width(), p->height()), QPointF(0, p->height())};
        for (int i = 0; i < 4; ++i) {
            const ON_Line ray = p->viewRay(corners[i]);
            ON_3dVector dir = ray.to - ray.from;
            const double along = dir * fwd;
            g.corners[size_t(i)] = along > 1e-12 ? ray.from + dir * (depth / along) : g.target;
        }
    }
    for (auto* v : m_viewports) v->setCameraGlyph(v == p ? ViewportWidget::CameraGlyph{} : g);
}

void MainWindow::syncParallelViews(ViewportWidget* from)
{
    if (!from || from->view() == ViewportWidget::View::Perspective) return;
    m_syncing = true;
    const double scale = from->pixelsPerUnit();
    const ON_3dPoint centre = from->viewCentre();
    for (auto* v : m_viewports)
        if (v != from && v->view() != ViewportWidget::View::Perspective && !v->locked()) v->setParallelFrame(scale, centre);
    m_syncing = false;
}

std::optional<bool> MainWindow::cameraAction(const QString& op, double value)
{
    ViewportWidget* vp = activeViewport();
    if (!vp) return std::nullopt;
    auto toggle = [value](bool now) { return value == -1 ? !now : value != 0; };
    // On / Off switches: value 1 on, 0 off, -1 the other way; -2 asks what it is now.
    if (op == u"showcamera") {
        if (value != -2) {
            m_showCamera = toggle(m_showCamera);
            updateCameraGlyphs();
        }
        return m_showCamera;
    }
    if (op == u"linkviews") {
        if (value != -2) {
            m_linkedViews = toggle(m_linkedViews);
            if (m_linkedViews) syncParallelViews(vp);
        }
        return m_linkedViews;
    }
    if (op == u"lockviewport") {
        if (value != -2) {
            vp->setLocked(toggle(vp->locked()));
            say(vp->locked() ? qtr("%1 locked.", vp->title()) : qtr("%1 unlocked.", vp->title()));
        }
        return vp->locked();
    }
    if (op == u"twopoint") {
        if (value != -2) {
            if (vp->view() != ViewportWidget::View::Perspective) {
                say(qtr("Two-point perspective is for a Perspective view."));
                return vp->twoPointPerspective();
            }
            if (vp->locked()) {
                say(qtr("%1 is locked.", vp->title()));
                return vp->twoPointPerspective();
            }
            vp->setTwoPointPerspective(toggle(vp->twoPointPerspective()));
            updateCameraGlyphs();
        }
        return vp->twoPointPerspective();
    }
    if (op == u"panel:annotationstyles") {  // docs/commands/annotation_styles.md (typed, not from a button)
        showPanel(5);
        return true;
    }
    if (op == u"synchronize") {
        if (vp->view() == ViewportWidget::View::Perspective) return false;
        for (auto* v : m_viewports) v->commitView();
        syncParallelViews(vp);
        for (auto* v : m_viewports) v->commitView();
        return true;
    }
    // The ops below change the active view's camera: not while it is locked.
    const bool changes = op == u"lens" || op == u"dollylens" || op == u"roll" || op.startsWith(u"placecamera:") ||
                         op.startsWith(u"placetarget:") || op.startsWith(u"turntable:start") || op.startsWith(u"walk:start") ||
                         op == u"walkstep";
    if (changes && vp->locked()) {
        say(qtr("%1 is locked: unlock it from its title menu, or with LockViewport.", vp->title()));
        return false;
    }
    if (op == u"lens" || op == u"dollylens") {
        vp->setLensLength(value, op == u"dollylens");
        updateCameraGlyphs();
        return true;
    }
    if (op == u"roll") {
        vp->setRoll(value);
        return true;
    }
    if (op.startsWith(u"placecamera:")) {
        const QList<double> n = numbersIn(op.mid(12));
        if (n.size() != 6) return false;
        const bool ok = vp->placeCamera(ON_3dPoint(n[0], n[1], n[2]), ON_3dPoint(n[3], n[4], n[5]));
        m_runner.setCPlane(vp->cplane());
        updateCameraGlyphs();
        return ok;
    }
    if (op.startsWith(u"placetarget:")) {
        const QList<double> n = numbersIn(op.mid(12));
        if (n.size() != 3) return false;
        const bool ok = vp->placeTarget(ON_3dPoint(n[0], n[1], n[2]));
        updateCameraGlyphs();
        return ok;
    }
    if (op == u"tool:zoomlens" || op == u"tool:dollyzoom") {
        for (auto* v : m_viewports)
            v->setDragTool(v->view() == ViewportWidget::View::Perspective
                               ? (op == u"tool:zoomlens" ? ViewportWidget::DragTool::ZoomLens : ViewportWidget::DragTool::DollyZoom)
                               : ViewportWidget::DragTool::None);
        return true;
    }
    if (op == u"tool:none") {
        for (auto* v : m_viewports) v->setDragTool(ViewportWidget::DragTool::None);
        return true;
    }
    if (op == u"turntable:start") {
        // A degree and a half every 30 ms: a turn in about 7 seconds, round and round until Esc. Value 1 (Turntable, One
        // cycle): 240 of them, one turn, then Turntable ends as with Enter.
        m_turning = vp;
        m_turnLeft = value == 1 ? 240 : -1;
        vp->commitView();
        if (!m_turntable) {
            m_turntable = new QTimer(this);
            m_turntable->setInterval(30);
            connect(m_turntable, &QTimer::timeout, this, [this] {
                if (m_turning) m_turning->turnAboutTarget(1.5);
                if (m_turnLeft > 0 && --m_turnLeft == 0) {
                    m_turntable->stop();
                    if (m_runner.active() && m_runner.runningName() == "Turntable") m_runner.input(dn::Input::enter());
                }
            });
        }
        m_turntable->start();
        return true;
    }
    if (op == u"walksize") {  // WalkAbout's step sizes: a share of the distance to the target, or (negative) a length
        m_walkShare = value > 0 ? value : m_walkShare;
        m_walkLength = value < 0 ? -value : 0;
        return true;
    }
    if (op == u"walkstep") {  // WalkAbout's buttons: one step forward, back, left, right, up or down (value 0 to 5)
        if (vp->view() != ViewportWidget::View::Perspective) return false;
        const double step = walkStep(vp);
        switch (int(value)) {
        case 0: vp->walk(step, 0, 0); break;
        case 1: vp->walk(-step, 0, 0); break;
        case 2: vp->walk(0, -step, 0); break;
        case 3: vp->walk(0, step, 0); break;
        case 4: vp->walk(0, 0, step); break;
        case 5: vp->walk(0, 0, -step); break;
        default: return false;
        }
        if (vp != m_walking) vp->commitView();  // a step on its own is one step back in the view history
        return true;
    }
    if (op == u"turntable:stop") {
        if (m_turntable) m_turntable->stop();
        if (m_turning) m_turning->commitView();
        m_turning = nullptr;
        return true;
    }
    if (op == u"walk:start") {
        if (vp->view() != ViewportWidget::View::Perspective) return false;
        m_walking = vp;
        vp->commitView();
        if (!m_walkFilter) {
            m_walkFilter = new WalkFilter([this](QObject* o, QEvent* e) { return walkEvent(o, e); }, this);
            qApp->installEventFilter(m_walkFilter);
        }
        return true;
    }
    if (op == u"walk:stop") {
        if (m_walkFilter) {
            qApp->removeEventFilter(m_walkFilter);
            m_walkFilter->deleteLater();
            m_walkFilter = nullptr;
        }
        if (m_walking) m_walking->commitView();
        m_walking = nullptr;
        return true;
    }
    // Other view changes are refused while the view is locked (the viewport says so itself for the mouse).
    const bool navigates = op.startsWith(u"tool:") || op.startsWith(u"zoom") || op.startsWith(u"setview:") ||
                           op.startsWith(u"cplaneview:") || op.startsWith(u"rotatecamera:") || op == u"plan" ||
                           op.startsWith(u"isometric:");
    if (navigates && vp->locked()) {
        say(qtr("%1 is locked: unlock it from its title menu, or with LockViewport.", vp->title()));
        return true;
    }
    return std::nullopt;
}

double MainWindow::walkStep(ViewportWidget* vp) const
{
    if (m_walkLength > 0) return m_walkLength;
    return std::max(vp->viewState().distance * m_walkShare, 1e-3);
}

bool MainWindow::walkEvent(QObject* o, QEvent* e)
{
    ViewportWidget* vp = m_walking;
    if (!vp) return false;
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        // A step as set by the Step Size buttons (a hundredth of the way to the target unless changed), ten times that
        // with Shift held; turning 3 degrees.
        const double step = walkStep(vp) * ((k->modifiers() & Qt::ShiftModifier) ? 10 : 1);
        switch (k->key()) {
        case Qt::Key_Up:
        case Qt::Key_W: vp->walk(step, 0, 0); return true;
        case Qt::Key_Down:
        case Qt::Key_S: vp->walk(-step, 0, 0); return true;
        case Qt::Key_A: vp->walk(0, -step, 0); return true;
        case Qt::Key_D: vp->walk(0, step, 0); return true;
        case Qt::Key_Left: vp->lookAround(3, 0); return true;
        case Qt::Key_Right: vp->lookAround(-3, 0); return true;
        case Qt::Key_E:
        case Qt::Key_PageUp: vp->walk(0, 0, step); return true;
        case Qt::Key_Q:
        case Qt::Key_PageDown: vp->walk(0, 0, -step); return true;
        default: return false;  // Esc and Enter go to the command line
        }
    }
    if (o != vp) return false;
    // A left drag in the walking view turns the head (the camera stays).
    static QPointF last;
    if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        last = static_cast<QMouseEvent*>(e)->position();
        return true;
    }
    if (e->type() == QEvent::MouseMove && (static_cast<QMouseEvent*>(e)->buttons() & Qt::LeftButton)) {
        const QPointF at = static_cast<QMouseEvent*>(e)->position();
        vp->lookAround(-(at.x() - last.x()) * 0.25, (at.y() - last.y()) * 0.25);
        last = at;
        return true;
    }
    if (e->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) return true;
    return false;
}

void MainWindow::restoreViewportCameras()
{
    const auto& views = m_doc.viewportViews();
    for (int i = 0; i < m_viewports.size() && i < int(views.size()); ++i) {
        ViewportWidget* vp = m_viewports[i];
        const ON_3dmView& v = views[size_t(i)];
        // Its grid from the file's view (docs/commands/grid_snap.md); the standard one when the file has none for it.
        vp->setGrid(v.m_vp.ViewportId() == ON_nil_uuid ? dn::GridSettings{} : dn::gridFromView(v));
        vp->setViewBitmap(dn::viewBitmapOf(v));  // batch 19: its background bitmap (docs/commands/views_windows.md)
        // 2026-12-30 (a user's report: a bridge out of the parallel views after opening its file again): a view the file has
        // no camera for shows the whole model, and so do the parallel views, unless the file has them locked.
        auto wholeModel = [&] {
            if (const ON_BoundingBox box = dn::zoomBox(m_doc, false); box.IsValid()) vp->zoomTo(box);
        };
        vp->setLocked(false);
        if (v.m_vp.ViewportId() == ON_nil_uuid || !v.m_vp.IsValidCamera()) {
            wholeModel();
            continue;
        }
        // The saved camera on a Perspective viewport (its lens, two-point perspective, tilt).
        const bool perspective = vp->view() == ViewportWidget::View::Perspective;
        if (perspective == v.m_vp.IsPerspectiveProjection() && (perspective || v.m_bLockedProjection)) vp->applyNamedView(v, false);
        else wholeModel();
        vp->setLocked(v.m_bLockedProjection);
    }
    if (activeViewport()) m_runner.setCPlane(activeViewport()->cplane());
    updateCameraGlyphs();
}

// ---------------------------------------------------------------- the control channel's camera

namespace {

QJsonArray pointJson(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }

std::optional<ON_3dPoint> pointFrom(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return std::nullopt;
    for (const QJsonValue& x : a)
        if (!x.isDouble()) return std::nullopt;
    return ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
}

}  // namespace

// Card 48D (docs/commands/proportions.md section 10): compose. The last composition set (what it aimed for and where the
// point landed), for the answer; the view's camera request reads it back (MainWindowControl).
QJsonObject& mcpLastCompose()
{
    static QJsonObject last;
    return last;
}

namespace {

// Frames a view so a point (or the middle of objects) lands on a named point of a root rectangle's armature fitted in the
// view (eye_UR of phi by default): optionally sized first so the objects fill a share of the frame's height, then moved
// across (the direction and lens kept) until the point lands within half a pixel. Empty when done, else why.
QString composeView(ViewportWidget* vp, const dn::Document& doc, const QJsonObject& spec, QJsonObject& info)
{
    ON_BoundingBox box;
    std::optional<ON_3dPoint> P;
    QJsonArray ids = spec.value(QStringLiteral("ids")).toArray();
    if (spec.contains(QStringLiteral("object"))) ids.append(spec.value(QStringLiteral("object")));
    for (const QJsonValue& v : ids)
        if (const dn::Object* o = doc.find(dn::ObjectId(v.toDouble()))) {
            const ON_BoundingBox b = dn::objectBox(doc, *o);
            if (b.IsValid()) box.Union(b);
        }
    if (!ids.isEmpty() && !box.IsValid()) return QStringLiteral("compose: no object with those ids.");
    if (box.IsValid()) P = box.Center();
    if (const QJsonArray p = spec.value(QStringLiteral("point")).toArray(); p.size() >= 2)
        P = ON_3dPoint(p.at(0).toDouble(), p.at(1).toDouble(), p.size() > 2 ? p.at(2).toDouble() : 0);
    if (!P) return QStringLiteral("compose: give object (an id), ids or point [x, y, z]: what to place.");
    std::string at = "eye_UR";
    if (const QJsonValue a = spec.value(QStringLiteral("at")); a.isArray() && a.toArray().size() == 2)
        at = QString::number(a.toArray().at(0).toDouble(), 'g', 12).toStdString() + "," + QString::number(a.toArray().at(1).toDouble(), 'g', 12).toStdString();
    else if (a.isString())
        at = a.toString().toStdString();
    const dn::proportion::dynamic::Composition c =
        dn::proportion::dynamic::compose(spec.value(QStringLiteral("root")).toString(QStringLiteral("phi")).toStdString(),
                                         spec.value(QStringLiteral("armature")).toString(QStringLiteral("whirling")).toStdString(), at, vp->width(), vp->height(),
                                         spec.value(QStringLiteral("eye")).toString(QStringLiteral("UR")).toStdString());
    if (!c.ok) return QStringLiteral("compose: ") + QString::fromStdString(c.why);
    const bool persp = vp->view() == ViewportWidget::View::Perspective;
    // sized: the objects' box a share of the frame's height
    const double fill = spec.value(QStringLiteral("fill")).toDouble(0);
    if (fill > 0 && box.IsValid()) {
        if (fill > 1) return QStringLiteral("compose: fill is a share of the frame's height, above 0, at most 1.");
        for (int k = 0; k < 4; ++k) {
            double y0 = 1e300, y1 = -1e300;
            for (int i = 0; i < 8; ++i) {
                const QPointF q = vp->worldToScreen(box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
                if (!std::isfinite(q.y())) continue;
                y0 = std::min(y0, q.y()), y1 = std::max(y1, q.y());
            }
            const double h = y1 - y0;
            if (!(h > 1)) break;
            const double factor = h / (fill * c.frameH);
            if (std::fabs(factor - 1) < 0.01) break;
            if (persp) {
                const ON_3dPoint E = vp->cameraLocation(), T = vp->targetPoint();
                vp->placeCamera(*P + (E - T) * factor, *P);
            } else {
                vp->zoomToScale(vp->pixelsPerUnit() / factor);
            }
        }
    }
    // moved across until the point lands where the armature says
    QPointF q;
    for (int k = 0; k < 8; ++k) {
        q = vp->worldToScreen(*P);
        if (!std::isfinite(q.x()) || !std::isfinite(q.y())) return QStringLiteral("compose: the point is behind the camera; turn the view to it first.");
        const double ex = c.px - q.x(), ey = c.py - q.y();
        if (std::hypot(ex, ey) < 0.5) break;
        ON_3dPoint eye;
        ON_3dVector fwd, up;
        double focal = 0;
        vp->cameraFrame(eye, fwd, up, focal);
        ON_3dVector right = ON_CrossProduct(fwd, up);
        right.Unitize(), up.Unitize();
        const double s = persp ? std::max(1e-6, vp->cameraLocation().DistanceTo(*P) * 0.01) : 10.0 / std::max(vp->pixelsPerUnit(), 1e-12);
        const QPointF qr = vp->worldToScreen(*P + right * s), qu = vp->worldToScreen(*P + up * s);
        const double a = (qr.x() - q.x()) / s, b = (qu.x() - q.x()) / s, cc = (qr.y() - q.y()) / s, d = (qu.y() - q.y()) / s;
        const double det = a * d - b * cc;
        if (std::fabs(det) < 1e-18) break;
        const double wx = (d * ex - b * ey) / det, wy = (-cc * ex + a * ey) / det;
        const ON_3dVector w = right * wx + up * wy;  // moving the point by w would bring it there: the camera goes the other way
        if (persp) vp->placeCamera(vp->cameraLocation() - w, vp->targetPoint() - w);
        else vp->placeTarget(vp->viewCentre() - w);
    }
    q = vp->worldToScreen(*P);
    info = QJsonObject{{"point", QString::fromStdString(c.point)},
                       {"u", c.u},
                       {"v", c.v},
                       {"root", spec.value(QStringLiteral("root")).toString(QStringLiteral("phi"))},
                       {"armature", spec.value(QStringLiteral("armature")).toString(QStringLiteral("whirling"))},
                       {"pixel", QJsonArray{c.px, c.py}},
                       {"landed", QJsonArray{q.x(), q.y()}},
                       {"frame", QJsonArray{c.frameX, c.frameY, c.frameW, c.frameH}},
                       {"what", QJsonArray{P->x, P->y, P->z}}};
    return {};
}

}  // namespace

bool MainWindow::cameraRequestSets(const QJsonObject& req)
{
    for (const char* k : {"lens", "angle", "eye", "target", "twopoint", "roll", "locked", "fit", "compose"})  // fit: card 37D; compose: 48D
        if (req.contains(QLatin1String(k))) return true;
    return false;
}

QJsonObject MainWindow::cameraJson(ViewportWidget* vp) const
{
    const bool persp = vp->view() == ViewportWidget::View::Perspective;
    ON_3dPoint eye;
    ON_3dVector fwd, up;
    double focal = 0;
    vp->cameraFrame(eye, fwd, up, focal);
    const ON_3dmView v = vp->namedView();
    QJsonObject o{{"viewport", vp->title()},
                  {"perspective", persp},
                  {"locked", vp->locked()},
                  {"size", QJsonArray{vp->width(), vp->height()}}};
    if (persp) {
        o["lens"] = vp->lensLength();
        o["angle"] = dn::viewAngleForLens(vp->lensLength());
        o["eye"] = pointJson(eye);
        o["target"] = pointJson(vp->targetPoint());
        o["direction"] = pointJson(ON_3dPoint(fwd));
        o["up"] = pointJson(ON_3dPoint(up));
        o["distance"] = vp->cameraLocation().DistanceTo(vp->targetPoint());
        o["roll"] = vp->roll();
        o["twopoint"] = vp->twoPointPerspective();
    } else {
        o["centre"] = pointJson(vp->viewCentre());
        o["direction"] = pointJson(ON_3dPoint(v.m_vp.CameraDirection()));
        o["up"] = pointJson(ON_3dPoint(v.m_vp.CameraUp()));
        o["pixelsPerUnit"] = vp->pixelsPerUnit();
    }
    // Card 36B: its background (reference) image, as kept in the 3dm.
    if (const auto& bm = vp->viewBitmap())
        o["background"] = QJsonObject{{"path", QString::fromStdString(bm->path)}, {"mode", bm->screen ? "screen" : "plane"},
                                      {"opacity", bm->opacity}, {"gray", bm->gray}, {"hidden", bm->hidden}};
    return o;
}

QString MainWindow::setCameraFromRequest(ViewportWidget* vp, const QJsonObject& req)
{
    if (!cameraRequestSets(req)) return {};
    auto has = [&](const char* k) { return req.contains(QLatin1String(k)); };
    if (has("locked")) {
        vp->setLocked(req.value(QStringLiteral("locked")).toBool());
        say(QStringLiteral("[AI] %1 %2").arg(vp->title(), vp->locked() ? QStringLiteral("locked") : QStringLiteral("unlocked")));  // i18n: not shown
    }
    const bool changes = has("lens") || has("angle") || has("eye") || has("target") || has("twopoint") || has("roll") || has("fit") || has("compose");
    if (!changes) return {};
    if (vp->locked()) return QStringLiteral("%1 is locked: send \"locked\": false first.").arg(vp->title());
    // The place and the target first (they may make it a Perspective view), then the lens and the rest.
    if (has("eye") || has("target")) {
        const auto eye = has("eye") ? pointFrom(req.value(QStringLiteral("eye"))) : std::optional<ON_3dPoint>(vp->cameraLocation());
        const auto target = has("target") ? pointFrom(req.value(QStringLiteral("target"))) : std::optional<ON_3dPoint>(vp->targetPoint());
        if (!eye || !target) return QStringLiteral("\"eye\" and \"target\" are world points [x, y, z].");
        if (vp->view() != ViewportWidget::View::Perspective && !has("eye")) {
            if (!vp->placeTarget(*target)) return QStringLiteral("The target could not be placed.");
        } else if (!vp->placeCamera(*eye, *target)) {
            return QStringLiteral("The camera and the target are at the same place.");
        }
    }
    const bool persp = vp->view() == ViewportWidget::View::Perspective;
    if ((has("lens") || has("angle") || has("twopoint") || has("roll")) && !persp)
        return QStringLiteral("%1 is a parallel view: a lens, tilt or two-point perspective needs a Perspective view (give \"eye\" to make it one).").arg(vp->title());
    if (has("lens")) {
        const double lens = req.value(QStringLiteral("lens")).toDouble();
        if (!(lens > 0)) return QStringLiteral("\"lens\" is a length in mm, more than 0.");
        vp->setLensLength(lens);
    } else if (has("angle")) {
        const double a = req.value(QStringLiteral("angle")).toDouble();
        if (!(a > 0 && a < 180)) return QStringLiteral("\"angle\" is between 0 and 180 degrees.");
        vp->setLensLength(dn::lensForViewAngle(a));
    }
    if (has("twopoint")) vp->setTwoPointPerspective(req.value(QStringLiteral("twopoint")).toBool());
    if (has("roll")) vp->setRoll(req.value(QStringLiteral("roll")).toDouble());
    if (has("fit"))  // card 37D: framed as ZoomExtents (all, or the ids given), the direction and lens kept
        if (const QString why = mcpFitView(vp, req.value(QStringLiteral("fit"))); !why.isEmpty()) return why;
    if (has("compose")) {  // card 48D: a point on a root rectangle's eye (or another named point of an armature)
        mcpLastCompose() = QJsonObject();
        QJsonObject info;
        if (const QString why = composeView(vp, m_doc, req.value(QStringLiteral("compose")).toObject(), info); !why.isEmpty()) return why;
        mcpLastCompose() = info;
    }
    if (vp == activeViewport()) m_runner.setCPlane(vp->cplane());
    updateCameraGlyphs();
    say(QStringLiteral("[AI] camera of %1 set").arg(vp->title()));  // i18n: not shown
    return {};
}

QJsonArray MainWindow::namedViewsJson() const
{
    QJsonArray out;
    for (const dn::NamedView& nv : m_doc.namedViews()) {
        const ON_Viewport& vp = nv.view.m_vp;
        QJsonObject o{{"name", QString::fromStdString(nv.name)}, {"perspective", vp.IsPerspectiveProjection()}};
        o["eye"] = pointJson(vp.CameraLocation());
        if (vp.TargetPoint().IsValid()) o["target"] = pointJson(vp.TargetPoint());
        double lens = 0;
        if (vp.IsPerspectiveProjection() && vp.GetCamera35mmLensLength(&lens)) o["lens"] = lens;
        if (vp.IsTwoPointPerspectiveProjection()) o["twopoint"] = true;
        out.append(o);
    }
    return out;
}
