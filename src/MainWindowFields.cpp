// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): field objects in the window (core/Fields.h).
//   MCP's `fields` tool (cmd "fields"):
//     op=list                                   the field objects, their layers, the objects they mask (Read Only)
//     op=kinds                                  every kind, its values and the sentences that ask for it (Read Only)
//     op=add kind= params= [around=] [name=]     a new field object; with id=: a layer added on it
//     op=set id= layer= params=                  a layer's values
//     op=remove id= layer= / op=move id= layer= to=
//     op=sample id= points=[[x,y,z]...] [layers=true]   the values (Read Only)
//     op=mask object= layer= id=                 a modifier layer masked by the field (id=0: no mask)
//   Each change is one undo step marked [AI]; the objects a field masks follow it in the same step.
//   The handles: with one field object selected its handles show in every viewport (a square each, joined to its centre);
//   dragging one changes the field at every move (its preview coarse, the objects it masks worked out coarse, nothing
//   recorded); the release keeps it as one undo step. Esc puts it back. The control channel's fields_ui lists the handles
//   and drags one with synthetic mouse events (the live test, its timings and pictures).
#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <algorithm>
#include <chrono>
#include <cmath>

#include "MainWindow.h"
#include "PropertiesPanel.h"
#include "ViewportWidget.h"
#include "core/Fields.h"
#include "core/Modifiers.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue infoJson(const dn::Info& info)
{
    const QByteArray j = QByteArray::fromStdString("[" + info.json() + "]");
    return QJsonDocument::fromJson(j).array().at(0);
}

// A JSON value as the text setFieldParam takes.
std::string valueText(const QJsonValue& v)
{
    auto number = [](double d) { return QString::number(d, 'g', 15).toStdString(); };
    if (v.isBool()) return v.toBool() ? "Yes" : "No";
    if (v.isDouble()) return number(v.toDouble());
    if (v.isString()) return v.toString().toStdString();
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (!a.isEmpty() && a.at(0).isArray()) {  // points (Remap)
            std::string out;
            for (const auto& p : a) out += (out.empty() ? "" : ";") + valueText(p);
            return out;
        }
        std::string out;
        for (const auto& x : a) out += (out.empty() ? "" : ",") + (x.isDouble() ? number(x.toDouble()) : x.toString().toStdString());
        return out;
    }
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("id"))) return "#" + number(o.value(QStringLiteral("id")).toDouble());
    }
    return {};
}

std::optional<dn::GrayImage> readGray(const std::string& path)
{
    QImage img(QString::fromStdString(path));
    if (img.isNull()) return std::nullopt;
    img = img.convertToFormat(QImage::Format_ARGB32);
    dn::GrayImage g;
    g.width = img.width(), g.height = img.height();
    g.values.reserve(size_t(g.width) * size_t(g.height));
    for (int y = 0; y < g.height; ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < g.width; ++x) g.values.push_back(float(qGray(line[x])) / 255.f);
    }
    return g;
}

dn::Projector fieldProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

}  // namespace

// ---- the handles -----------------------------------------------------------------------------------------------------------------

class FieldHandleController {
public:
    explicit FieldHandleController(dn::Document& doc) : m_doc(doc) {}

    struct Stats {
        int moves = 0;
        double meanMs = 0, maxMs = 0;
        int masked = 0;
    };

    void refresh()
    {
        if (m_drag) return;
        m_id = 0;
        m_def.reset();
        const auto sel = m_doc.selected();
        if (sel.size() != 1) return;
        const dn::Object* o = m_doc.find(sel.front());
        if (!o || !o->geometry || o->hidden || o->locked) return;
        if (auto f = dn::fieldOf(*o->geometry)) m_id = o->id, m_def = f;
    }
    bool shown() const { return m_def != nullptr; }
    bool dragging() const { return m_drag; }
    dn::ObjectId field() const { return m_id; }
    std::vector<dn::FieldHandle> handles() const { return m_def ? dn::fieldHandles(m_dragDef ? *m_dragDef : *m_def) : std::vector<dn::FieldHandle>{}; }
    const Stats& stats() const { return m_stats; }

    int pick(const ViewportWidget* vp, const QPointF& at) const
    {
        const auto hs = handles();
        const dn::Projector proj = fieldProjector(vp);
        int best = -1;
        double bestD = 9;
        for (size_t i = 0; i < hs.size(); ++i) {
            const ON_2dPoint s = proj(hs[i].at);
            if (!s.IsValid()) continue;
            const double d = std::hypot(s.x - at.x(), s.y - at.y());
            if (d < bestD) bestD = d, best = int(i);
        }
        return best;
    }

    bool press(const ViewportWidget* vp, const QPointF& at)
    {
        if (!m_def) return false;
        const int i = pick(vp, at);
        if (i < 0) return false;
        const auto hs = handles();
        m_layer = hs[size_t(i)].layer, m_handle = hs[size_t(i)].name;
        const ON_Line ray = vp->viewRay(at);
        ON_3dVector n = ray.Direction();
        if (!n.Unitize()) return false;
        m_plane = ON_Plane(hs[size_t(i)].at, n);  // dragged across the view, through where the handle was
        m_grabOffset = hs[size_t(i)].at - onPlane(ray);
        m_drag = true;
        m_dragDef = std::make_shared<dn::FieldDef>(*m_def);
        m_before.clear();
        m_fieldBefore = m_doc.find(m_id)->geometry;
        m_stats = {};
        return true;
    }

    bool move(const ViewportWidget* vp, const QPointF& at)
    {
        if (!m_drag) return false;
        const auto t0 = std::chrono::steady_clock::now();
        const ON_3dPoint to = onPlane(vp->viewRay(at)) + m_grabOffset;
        dn::FieldDef f = *m_def;
        if (!dn::moveFieldHandle(f, m_layer, m_handle, to)) return true;
        *m_dragDef = f;
        m_doc.swapGeometry(m_id, dn::fieldGeometry(f, 1500));  // the preview coarse while dragging
        m_stats.masked = dn::showMaskedLive(m_doc, m_id, f, &m_before);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        m_stats.meanMs = (m_stats.meanMs * m_stats.moves + ms) / (m_stats.moves + 1);
        m_stats.maxMs = std::max(m_stats.maxMs, ms);
        ++m_stats.moves;
        return true;
    }

    bool release()
    {
        if (!m_drag) return false;
        putBack();
        m_drag = false;
        if (m_stats.moves > 0) {
            m_doc.beginUndo("Drag field handle");
            std::string why;
            if (dn::setField(m_doc, m_id, *m_dragDef, &why)) m_doc.endUndo();
            else m_doc.cancelUndo();
        }
        m_dragDef.reset();
        refresh();
        return true;
    }

    void cancel()
    {
        if (!m_drag) return;
        putBack();
        m_drag = false;
        m_dragDef.reset();
    }

    void paint(QPainter& p, const ViewportWidget* vp) const
    {
        if (!m_def) return;
        const dn::Projector proj = fieldProjector(vp);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        for (const auto& h : handles()) {
            const ON_2dPoint s = proj(h.at);
            if (!s.IsValid()) continue;
            if (h.anchor.IsValid()) {
                const ON_2dPoint a = proj(h.anchor);
                if (a.IsValid()) {
                    p.setPen(QPen(QColor(40, 40, 40, 200), 1.2, Qt::DashLine));
                    p.drawLine(QPointF(a.x, a.y), QPointF(s.x, s.y));
                }
            }
        }
        for (const auto& h : handles()) {
            const ON_2dPoint s = proj(h.at);
            if (!s.IsValid()) continue;
            const bool centre = h.name == "center" || h.name == "origin" || h.name == "start";
            const QColor fill = centre ? QColor(255, 255, 255) : h.name == "falloff" ? QColor(250, 200, 60) : QColor(235, 120, 40);
            p.setPen(QPen(QColor(30, 30, 30), 1.4));
            p.setBrush(fill);
            const double r = centre ? 5.5 : 4.5;
            p.drawRect(QRectF(s.x - r, s.y - r, 2 * r, 2 * r));
        }
        p.restore();
    }

private:
    ON_3dPoint onPlane(const ON_Line& ray) const
    {
        double t = 0;
        if (!ON_Intersect(ray, m_plane, &t)) return m_plane.origin;
        return ray.PointAt(t);
    }
    void putBack()
    {
        for (const auto& [id, g] : m_before)
            if (m_doc.find(id)) m_doc.swapGeometry(id, g);
        m_before.clear();
        if (m_fieldBefore && m_doc.find(m_id)) m_doc.swapGeometry(m_id, m_fieldBefore);
    }

    dn::Document& m_doc;
    dn::ObjectId m_id = 0;
    std::shared_ptr<const dn::FieldDef> m_def;
    std::shared_ptr<dn::FieldDef> m_dragDef;
    bool m_drag = false;
    std::string m_layer, m_handle;
    ON_Plane m_plane;
    ON_3dVector m_grabOffset = ON_3dVector::ZeroVector;
    std::vector<std::pair<dn::ObjectId, std::shared_ptr<const ON_Geometry>>> m_before;
    std::shared_ptr<const ON_Geometry> m_fieldBefore;
    Stats m_stats;
};

namespace {

class FieldHandleFilter : public QObject {
public:
    FieldHandleFilter(QObject* parent, FieldHandleController* c, std::function<bool()> allowed, std::function<void()> changed)
        : QObject(parent), m_c(c), m_allowed(std::move(allowed)), m_changed(std::move(changed))
    {
        setObjectName(QStringLiteral("fieldHandlesFilter"));
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        const QEvent::Type t = e->type();
        if (t == QEvent::KeyPress && m_c->dragging() && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            m_c->cancel();
            m_changed();
            return true;
        }
        if (t != QEvent::MouseButtonPress && t != QEvent::MouseMove && t != QEvent::MouseButtonRelease) return false;
        auto* vp = qobject_cast<ViewportWidget*>(o);
        if (!vp) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        if (t == QEvent::MouseButtonPress) {
            if (me->button() != Qt::LeftButton || (me->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier)) || !m_allowed() || !m_c->shown())
                return false;
            if (!m_c->press(vp, me->position())) return false;
            m_vp = vp;
            return true;
        }
        if (t == QEvent::MouseMove) {
            if (m_vp && vp == m_vp && m_c->dragging()) {
                m_c->move(vp, me->position());
                m_changed();
                return true;
            }
            return false;
        }
        if (m_vp && vp == m_vp && me->button() == Qt::LeftButton) {
            m_vp = nullptr;
            m_c->release();
            m_changed();
            return true;
        }
        return false;
    }

private:
    FieldHandleController* m_c;
    std::function<bool()> m_allowed;
    std::function<void()> m_changed;
    QPointer<ViewportWidget> m_vp;
};

}  // namespace

void MainWindow::installFieldHandles()
{
    if (m_fieldHandles) return;
    m_fieldHandles = new FieldHandleController(m_doc);
    FieldHandleController* c = m_fieldHandles;
    qApp->installEventFilter(new FieldHandleFilter(this, c, [this] { return !m_runner.active(); }, [this] {
        for (ViewportWidget* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    }));
    // Each viewport's own window's handles (the painter is one for every window; capturing this window's controller
    // painted it, with this window's document, in every window, and on after this one was closed).
    ViewportWidget::setFieldPainter([](const ViewportWidget* vp, QPainter& p) {
        if (const MainWindow* w = MainWindow::showing(vp); w && w->m_fieldHandles) w->m_fieldHandles->paint(p, vp);
    });
}

void MainWindow::fieldHandlesDocChanged()
{
    if (m_fieldHandles && !m_fieldHandles->dragging()) m_fieldHandles->refresh();
}

// fields_ui (the control channel only; tests and pictures): op=handles (the selected field's handles, with where they are in
// a viewport), op=drag (id=, layer=, handle=, to=[x,y,z], viewport=, steps=, release=true: a handle dragged with synthetic
// mouse events across the view's plane through it, timed).
QJsonObject MainWindow::fieldsUiRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    installFieldHandles();
    FieldHandleController* c = m_fieldHandles;
    const QString title = req.value(QStringLiteral("viewport")).toString(QStringLiteral("Perspective"));
    ViewportWidget* vp = nullptr;
    for (ViewportWidget* v : m_viewports)
        if (!vp && v->isVisible() && v->title().compare(title, Qt::CaseInsensitive) == 0) vp = v;
    if (!vp) return fail(QStringLiteral("No viewport %1.").arg(title));
    if (req.contains(QStringLiteral("id")) && !c->dragging()) {
        const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
        if (!m_doc.find(id)) return fail(QStringLiteral("No object %1.").arg(qint64(id)));
        m_doc.setSelection({id});
    }
    c->refresh();
    if (!c->shown()) return fail(QStringLiteral("Select one field object (id=)."));
    auto rows = [&]() {
        QJsonArray a;
        for (const auto& h : c->handles()) {
            const QPointF s = vp->worldToScreen(h.at);
            a.append(QJsonObject{{"layer", q(h.layer)}, {"handle", q(h.name)}, {"at", QJsonArray{h.at.x, h.at.y, h.at.z}}, {"screen", QJsonArray{s.x(), s.y()}}});
        }
        return a;
    };
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("handles"));
    if (op == u"handles") return {{"ok", true}, {"id", qint64(c->field())}, {"handles", rows()}};
    if (op != u"drag") return fail(QStringLiteral("fields_ui op is handles or drag."));
    const std::string layer = req.value(QStringLiteral("layer")).toString().toStdString();
    const std::string handle = req.value(QStringLiteral("handle")).toString().toStdString();
    std::optional<ON_3dPoint> from;
    for (const auto& h : c->handles())
        if ((layer.empty() || h.layer == layer) && h.name == handle) from = h.at;
    if (!from) return fail(QStringLiteral("No handle %1 (op=handles lists them).").arg(q(handle)));
    const QJsonArray to = req.value(QStringLiteral("to")).toArray();
    if (to.size() < 3) return fail(QStringLiteral("to=[x, y, z]: where the handle goes."));
    const ON_3dPoint end(to.at(0).toDouble(), to.at(1).toDouble(), to.at(2).toDouble());
    const QPointF a = vp->worldToScreen(*from), b = vp->worldToScreen(end);
    const int steps = std::clamp(req.value(QStringLiteral("steps")).toInt(24), 1, 1000);
    auto send = [vp](QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent e(type, pos, vp->mapToGlobal(pos), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(vp, &e);
    };
    const size_t undoBefore = m_doc.undoNames().size();
    send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
    if (!c->dragging()) {
        send(QEvent::MouseButtonRelease, a, Qt::LeftButton, Qt::NoButton);
        return fail(QStringLiteral("The handle did not start a drag (is it hidden behind the camera?)."));
    }
    QElapsedTimer all;
    all.start();
    for (int i = 1; i <= steps; ++i) {
        send(QEvent::MouseMove, a + (b - a) * (double(i) / steps), Qt::NoButton, Qt::LeftButton);
        vp->repaint();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    const double wall = all.nsecsElapsed() / 1e6;
    QJsonObject out{{"ok", true},
                    {"frames", QJsonObject{{"steps", steps}, {"mean_ms", c->stats().meanMs}, {"max_ms", c->stats().maxMs}, {"masked", c->stats().masked},
                                           {"wall_ms", wall}, {"wall_per_frame_ms", wall / steps}}}};
    if (req.value(QStringLiteral("release")).toBool(true)) {
        send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
        out["undo_steps"] = int(m_doc.undoNames().size() - undoBefore);
    }
    out["handles"] = rows();
    return out;
}

// ---- MCP's fields tool --------------------------------------------------------------------------------------------------------------

QJsonObject MainWindow::mcpFieldsRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (op == u"kinds") return QJsonObject{{"ok", true}, {"kinds", infoJson(dn::fieldKindsInfo())}};
    auto fieldJson = [&](const dn::Object& o) {
        QJsonObject e = infoJson(dn::fieldInfo(*dn::fieldOf(*o.geometry), &m_doc)).toObject();
        e["id"] = qint64(o.id);
        if (!o.name.empty()) e["name"] = q(o.name);
        QJsonArray masks;
        for (dn::ObjectId m : dn::maskedBy(m_doc, o.id)) masks.append(qint64(m));
        e["masks"] = masks;
        e.remove(QStringLiteral("how"));
        return e;
    };
    auto isFieldObject = [&](dn::ObjectId id) {
        const dn::Object* o = m_doc.find(id);
        return o && o->geometry && dn::isField(*o->geometry);
    };
    if (op == u"list") {
        QJsonArray all;
        for (const dn::Object& o : m_doc.objects())
            if (o.geometry && dn::isField(*o.geometry)) all.append(fieldJson(o));
        return {{"ok", true}, {"fields", all}};
    }
    const dn::ObjectId id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    const QString layerText = req.value(QStringLiteral("layer")).isDouble() ? QString::number(req.value(QStringLiteral("layer")).toInt())
                                                                             : req.value(QStringLiteral("layer")).toString();
    if (op == u"sample") {
        if (!isFieldObject(id)) return fail(QStringLiteral("Give the field object's id (op=list lists them)."));
        const auto f = dn::fieldOf(*m_doc.find(id)->geometry);
        const QJsonArray pts = req.value(QStringLiteral("points")).toArray();
        if (pts.isEmpty()) return fail(QStringLiteral("sample: points=[[x,y,z], ...]."));
        if (pts.size() > 100000) return fail(QStringLiteral("sample: at most 100000 points at a time."));
        QJsonArray values, per, echo;
        const bool layers = req.value(QStringLiteral("layers")).toBool();
        for (const auto& pv : pts) {
            const QJsonArray a = pv.toArray();
            if (a.size() < 2) return fail(QStringLiteral("sample: each point is [x,y,z]."));
            const ON_3dPoint p(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0.0);
            values.append(dn::fieldValue(*f, p));
            echo.append(QJsonArray{p.x, p.y, p.z});
            if (layers) {
                QJsonArray l;
                for (const auto& x : f->layers) l.append(dn::layerValue(x, p));
                per.append(l);
            }
        }
        QJsonObject out{{"ok", true}, {"id", qint64(id)}, {"points", echo}, {"values", values}};
        if (layers) out["layer_values"] = per;
        return out;
    }
    std::string why;
    bool ok = false;
    auto change = [&](const QString& name, const std::function<bool()>& f) {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        m_doc.beginUndo(("[AI] fields " + name).toStdString());
        ok = f();
        if (ok) m_doc.endUndo();
        else m_doc.cancelUndo();
        for (auto* v : m_viewports) v->update();
        if (m_propertiesPanel) m_propertiesPanel->refresh();
    };
    const QJsonObject params = req.value(QStringLiteral("params")).toObject();
    auto setAll = [&](dn::FieldLayer& l) {
        for (auto it = params.begin(); it != params.end(); ++it)
            if (!dn::setFieldParam(l, it.key().toStdString(), valueText(it.value()), &m_doc, why, readGray)) return false;
        return true;
    };
    auto answer = [&](dn::ObjectId fid, const QString& note) {
        QJsonObject o{{"ok", true}, {"note", note}};
        QJsonArray fs;
        if (const dn::Object* x = m_doc.find(fid); x && x->geometry && dn::isField(*x->geometry)) fs.append(fieldJson(*x));
        o["fields"] = fs;
        return o;
    };
    if (op == u"mask") {
        const dn::ObjectId obj = dn::ObjectId(req.value(QStringLiteral("object")).toDouble());
        const dn::Object* o = m_doc.find(obj);
        if (!o) return fail(QStringLiteral("mask: object= the object whose modifier layer to mask (get_scene lists them)."));
        if (!o->modifiers) return fail(QStringLiteral("Object %1 has no modifiers (modifiers op=add adds one).").arg(qint64(obj)));
        const int i = dn::layerIndex(*o->modifiers, layerText.toStdString());
        if (i < 0) return fail(QStringLiteral("mask: layer= the modifier layer (\"m1\"; modifiers op=list lists them)."));
        if (id && !isFieldObject(id)) return fail(QStringLiteral("Object %1 is no field (op=list lists them).").arg(qint64(id)));
        auto s = dn::editedCopy(*o->modifiers, size_t(i));
        if (!dn::setParam(s->layers[size_t(i)], "Mask", id ? "#" + std::to_string(id) : std::string("None"), &m_doc, why)) return fail(q(why));
        std::vector<std::string> problems;
        change(QStringLiteral("mask"), [&] { return dn::applyStack(m_doc, obj, s, &why, &problems); });
        if (!ok) return fail(q(why));
        QJsonObject out = answer(id, id ? QStringLiteral("Object %1's layer %2 (%3) is masked by field %4: %5.")
                                              .arg(qint64(obj))
                                              .arg(q(s->layers[size_t(i)].id), q(dn::modifierKindName(s->layers[size_t(i)].kind)))
                                              .arg(qint64(id))
                                              .arg(q(dn::modifierMaskMeaning(s->layers[size_t(i)].kind)))
                                        : QStringLiteral("Object %1's layer %2 has no mask now.").arg(qint64(obj)).arg(q(s->layers[size_t(i)].id)));
        QJsonArray p;
        for (const auto& x : problems) p.append(q(x));
        if (!p.isEmpty()) out["problems"] = p;
        return out;
    }
    if (op == u"add") {
        const std::string kindName = req.value(QStringLiteral("kind")).toString().toStdString();
        const auto kind = dn::fieldKindNamed(kindName);
        if (!kind) return fail(QStringLiteral("Unknown kind \"%1\" (Sphere, Box, Linear, Radial, Curve, Object, Noise, Image; op=kinds).").arg(q(kindName)));
        if (id) {  // a layer on an existing field
            if (!isFieldObject(id)) return fail(QStringLiteral("Object %1 is no field (op=list lists them).").arg(qint64(id)));
            dn::FieldDef f = *dn::fieldOf(*m_doc.find(id)->geometry);
            dn::FieldLayer l = dn::defaultFieldLayer(*kind, dn::fieldExtent(f));
            l.id = "f" + std::to_string(f.nextId++);
            l.blend = dn::FieldBlend::Multiply;
            if (!setAll(l)) return fail(q(why));
            f.layers.push_back(l);
            change(QStringLiteral("add"), [&] { return dn::setField(m_doc, id, f, &why); });
            if (!ok) return fail(q(why));
            say(QStringLiteral("[AI] EditField Add=%1 (field %2)").arg(q(dn::fieldKindName(*kind))).arg(qint64(id)));  // i18n: as is
            return answer(id, QStringLiteral("Layer %1 added on field %2.").arg(q(l.id)).arg(qint64(id)));
        }
        ON_BoundingBox box;
        for (const auto& v : req.value(QStringLiteral("around")).toArray())
            if (const dn::Object* o = m_doc.find(dn::ObjectId(v.toDouble())); o && o->geometry) box.Union(o->geometry->BoundingBox());
        dn::FieldDef f;
        dn::FieldLayer l = dn::defaultFieldLayer(*kind, box);
        l.id = "f" + std::to_string(f.nextId++);
        if (!setAll(l)) return fail(q(why));
        f.layers.push_back(l);
        dn::ObjectId made = 0;
        change(QStringLiteral("add"), [&] {
            made = dn::addField(m_doc, f, req.value(QStringLiteral("name")).toString().toStdString());
            if (!made) why = "the field could not be added";
            return made != 0;
        });
        if (!ok) return fail(q(why));
        say(QStringLiteral("[AI] AddField Type=%1: object %2").arg(q(dn::fieldKindName(*kind))).arg(qint64(made)));  // i18n: as is
        return answer(made, QStringLiteral("Field object %1 added. Mask a modifier layer with it: fields op=mask object=<id> layer=m1 id=%1; or drive a cloner "
                                                     "with it: modifiers op=add id=<cloner> type=Field params={\"Field\": \"#%1\", ...} (card 62F).").arg(qint64(made)));
    }
    if (!isFieldObject(id)) return fail(QStringLiteral("Give the field object's id (op=list lists them)."));
    dn::FieldDef f = *dn::fieldOf(*m_doc.find(id)->geometry);
    const int i = dn::fieldLayerIndex(f, layerText.toStdString());
    if (i < 0) return fail(QStringLiteral("Give layer= (an id such as \"f2\", an index, or a kind only one layer has); op=list lists them."));
    QString note;
    if (op == u"set") {
        if (params.isEmpty()) return fail(QStringLiteral("set: params={\"Name\": value, ...} (op=kinds gives each kind's names)."));
        if (!setAll(f.layers[size_t(i)])) return fail(q(why));
        note = QStringLiteral("Layer %1 changed.").arg(q(f.layers[size_t(i)].id));
    } else if (op == u"remove") {
        note = QStringLiteral("Layer %1 removed.").arg(q(f.layers[size_t(i)].id));
        f.layers.erase(f.layers.begin() + i);
    } else if (op == u"move") {
        if (!req.contains(QStringLiteral("to"))) return fail(QStringLiteral("move: to= the new place (0 is worked out first)."));
        const int to = std::clamp(req.value(QStringLiteral("to")).toInt(), 0, int(f.layers.size()) - 1);
        const dn::FieldLayer l = f.layers[size_t(i)];
        f.layers.erase(f.layers.begin() + i);
        f.layers.insert(f.layers.begin() + to, l);
        note = QStringLiteral("Layer %1 moved to %2.").arg(q(l.id)).arg(to);
    } else {
        return fail(QStringLiteral("Unknown op %1 (list, kinds, add, set, remove, move, sample, mask).").arg(op));
    }
    const size_t masked = dn::maskedBy(m_doc, id).size();
    change(op, [&] { return dn::setField(m_doc, id, f, &why); });
    if (!ok) return fail(q(why));
    if (masked) note += QStringLiteral(" The %1 object%2 it masks followed.").arg(masked).arg(masked == 1 ? QString() : QStringLiteral("s"));
    return answer(id, note);
}
