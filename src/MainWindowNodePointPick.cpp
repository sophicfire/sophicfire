// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): a Pick Points node's pick mode in the viewports. The controller
// (NodePointPickUi.h) is hooked to every viewport by an event filter on the application (while it is on, left presses in
// a viewport are its own and Enter / Esc end it wherever the keyboard is) and one painter drawn over every viewport.
// nodes op=pickpoints sets or reads a Pick Points node's picks (by candidate index, by points near which to pick, by a
// region rule) or a Points by Region node's rule; op=pickmode (the control channel) starts, clicks in and ends the mode.
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QThread>

#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "NodePointPickUi.h"
#include "ViewportWidget.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PointPick.h"

using dn::nodes::NodeId;
namespace pk = dn::nodes::pick;

namespace {

dn::Projector projectorOf(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

NodePointPickController::View viewOf(ViewportWidget* vp)
{
    NodePointPickController::View v;
    v.project = projectorOf(vp);
    v.ray = [vp](const QPointF& s) { return vp->viewRay(s); };
    return v;
}

QJsonArray xyz(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }

std::optional<ON_3dPoint> pointFrom(const QJsonValue& v)
{
    if (!v.isArray() || v.toArray().size() < 2) return std::nullopt;
    const QJsonArray a = v.toArray();
    return ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.size() > 2 ? a.at(2).toDouble() : 0.0);
}

}  // namespace

void MainWindow::installNodePointPick()
{
    if (m_nodePointPick || !m_nodeEditor) return;
    auto* c = new NodePointPickController(m_nodeEditor);
    m_nodePointPick = c;
    // Card NPICK-2: the filter lives with the controller (NodePointPickUi), so the panel tests drive the same one.
    qApp->installEventFilter(new NodePointPickFilter(
        c, [](QObject* o) { return qobject_cast<ViewportWidget*>(o) != nullptr; },
        [](QObject* o) {
            auto* vp = qobject_cast<ViewportWidget*>(o);
            return vp ? viewOf(vp) : NodePointPickController::View{};
        }));
    // A model command started while picking ends the pick first (the picks kept).
    m_runner.onStarted([this](const std::string&) {
        if (m_nodePointPick && m_nodePointPick->active()) m_nodePointPick->finish();
    });
    connect(c, &NodePointPickController::changed, this, [this] {
        for (ViewportWidget* v : m_viewports) v->update();
    });
    QPointer<NodePointPickController> guard(c);
    ViewportWidget::setPointPickPainter([guard](const ViewportWidget* vp, QPainter& p) {
        if (guard) guard->paint(p, projectorOf(vp), vp);
    });
    m_nodeEditor->pointPickStarter = [this](NodeId id) {
        if (!m_nodePointPick) return;
        if (m_runner.active()) {
            // Card NPICK-2 (the user, 12-07: a PlanarSrf started by a stray Enter waited for curves, and Pick in View only
            // said it waited): a command waiting for input is cancelled, and picking starts.
            const QString name = QString::fromStdString(m_runner.runningName());
            m_runner.input(dn::Input::escape());
            if (m_runner.active()) {
                say(qtr("Pick in View waits until %1 is finished.", name));
                return;
            }
            say(qtr("%1 was waiting for input: cancelled, to pick points.", name));
        }
        if (m_nodePointPick->start(id)) {
            raise();
            activateWindow();
        }
    };
}

QJsonObject MainWindow::nodePointPickControl(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    NodeEditorWindow* ed = nodeEditor(true);
    installNodePointPick();
    NodePointPickController* c = m_nodePointPick;
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    if (!c) return fail(QStringLiteral("The pick mode is not ready."));
    auto settle = [&] {
        QElapsedTimer t;
        t.start();
        while (ed->computing() && t.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
    };
    dn::nodes::Graph& g = ed->graph();
    const NodeId id = NodeId(req.value(QStringLiteral("id")).toVariant().toULongLong());
    const dn::nodes::Node* n = g.node(id);
    // What a Pick Points (or Points by Region) node gives now.
    auto answer = [&](QJsonObject out) {
        settle();
        const dn::nodes::Node* m = g.node(id);
        const dn::nodes::NodeState* s = g.state(id);
        out["ok"] = true;
        out["id"] = qint64(id);
        if (m && m->kind == pk::kPickKind) {
            const auto picks = pk::readPicks(m->prop(pk::kPicksProp));
            const dn::nodes::Tree input = g.inputTree(id, pk::kInput);
            const double merge = pk::mergeDistance(g, id, m_doc.absoluteTolerance());
            const pk::Resolved r = pk::resolve(picks, input, merge);
            QJsonArray rows;
            for (size_t i = 0; i < picks.size(); ++i) {
                QJsonObject row{{"on", QString::fromLatin1(pk::onName(picks[i].on))}, {"path", QString::fromStdString(dn::nodes::pathText(picks[i].path))},
                                {"item", picks[i].item}};
                if (i < r.points.size()) row["point"] = xyz(r.points[i]);
                if (i < r.indices.size() && r.indices[i] >= 0) row["index"] = r.indices[i];
                if (picks[i].on == pk::On::Curve) row["t"] = picks[i].a;
                if (picks[i].on == pk::On::Face) row["face"] = picks[i].index, row["u"] = picks[i].a, row["v"] = picks[i].b;
                if (picks[i].on == pk::On::MeshFace) row["face"] = picks[i].index;
                rows.append(row);
            }
            out["picks"] = rows;
            const auto cs = pk::candidates(input, merge);
            out["candidates"] = int(cs.size());
            if (req.value(QStringLiteral("list")).toBool()) {
                QJsonArray list;
                for (size_t i = 0; i < cs.size() && i < 500; ++i) list.append(QJsonObject{{"index", int(i)}, {"point", xyz(cs[i].point)}});
                out["candidate_points"] = list;
            }
        }
        if (s) {
            QJsonArray pts, idx;
            if (!s->outputs.empty())
                for (const auto& v : s->outputs[0])
                    if (const ON_3dPoint* p = v.asPoint()) pts.append(xyz(*p));
            if (s->outputs.size() > 2)
                for (const auto& v : s->outputs[2])
                    if (const long long* i = v.asInteger()) idx.append(qint64(*i));
            out["points"] = pts;
            out["indices"] = idx;
            if (s->outputs.size() > 1) out["rest_count"] = int(s->outputs[1].size());
            if (!s->error.empty()) out["error_on_node"] = QString::fromStdString(s->error);
            QJsonArray w;
            for (const auto& x : s->warnings) w.append(QString::fromStdString(x));
            if (!w.isEmpty()) out["warnings"] = w;
        }
        return out;
    };

    if (op == u"pickpoints") {
        if (!n || (n->kind != pk::kPickKind && n->kind != pk::kRegionKind))
            return fail(QStringLiteral("pickpoints takes id= of a Pick Points (pt.pick) or Points by Region (pt.pick.region) node."));
        const QJsonObject region = req.value(QStringLiteral("region")).toObject();
        if (n->kind == pk::kRegionKind) {
            // The rule's inputs, as named in region= (mode, z, tolerance, corner_a, corner_b, distance, count).
            if (!region.isEmpty()) {
                bool okEdit = ed->edit(qtr("Points by Region"), [&] {
                    using dn::nodes::Value;
                    if (region.contains(QStringLiteral("mode"))) g.setValue(id, "Mode", {Value::text(region.value(QStringLiteral("mode")).toString().toStdString())});
                    if (region.contains(QStringLiteral("z"))) g.setValue(id, "Z", {Value::number(region.value(QStringLiteral("z")).toDouble())});
                    if (region.contains(QStringLiteral("tolerance"))) g.setValue(id, "Tolerance", {Value::number(region.value(QStringLiteral("tolerance")).toDouble())});
                    if (region.contains(QStringLiteral("distance"))) g.setValue(id, "Distance", {Value::number(region.value(QStringLiteral("distance")).toDouble())});
                    if (region.contains(QStringLiteral("count"))) g.setValue(id, "Count", {Value::integer(region.value(QStringLiteral("count")).toInt())});
                    if (auto p = pointFrom(region.value(QStringLiteral("corner_a")))) g.setValue(id, "Corner A", {Value::point(*p)});
                    if (auto p = pointFrom(region.value(QStringLiteral("corner_b")))) g.setValue(id, "Corner B", {Value::point(*p)});
                });
                if (!okEdit) return fail(QStringLiteral("Busy computing."));
            }
            return answer({});
        }
        // A Pick Points node: indices=, near_points= (the candidate nearest each point), on_points= (the nearest point on the
        // geometry to each point), region= (the candidates the rule takes); mode=set (default) | add | remove; clear=true.
        const QString mode = req.value(QStringLiteral("mode")).toString(QStringLiteral("set"));
        const bool changing = req.contains(QStringLiteral("indices")) || req.contains(QStringLiteral("near_points")) || req.contains(QStringLiteral("on_points")) ||
                              !region.isEmpty() || req.value(QStringLiteral("clear")).toBool();
        QJsonObject out;
        if (changing) {
            settle();
            const dn::nodes::Tree input = g.inputTree(id, pk::kInput);
            const double merge = pk::mergeDistance(g, id, m_doc.absoluteTolerance());
            std::vector<pk::Pick> given;
            int bad = 0;
            if (req.value(QStringLiteral("indices")).isArray()) {
                std::vector<long long> idx;
                for (const auto& x : req.value(QStringLiteral("indices")).toArray()) idx.push_back(x.toVariant().toLongLong());
                given = pk::picksFromIndices(input, idx, &bad, merge);
            }
            for (const char* key : {"near_points", "on_points"})
                for (const auto& x : req.value(QLatin1String(key)).toArray()) {
                    const auto p = pointFrom(x);
                    if (!p) {
                        ++bad;
                        continue;
                    }
                    const auto pick = std::string(key) == "near_points" ? pk::pickNearestCandidate(input, *p, merge) : pk::pickOnNearest(input, *p, merge);
                    if (pick) pk::addPick(given, *pick);
                    else ++bad;
                }
            if (!region.isEmpty()) {
                const auto cs = pk::candidates(input, merge);
                std::vector<ON_3dPoint> pts;
                for (const auto& cand : cs) pts.push_back(cand.point);
                pk::Region r;
                r.mode = region.value(QStringLiteral("mode")).toString(QStringLiteral("BelowZ")).toStdString();
                r.z = region.value(QStringLiteral("z")).toDouble(0);
                r.tolerance = region.value(QStringLiteral("tolerance")).toDouble(m_doc.absoluteTolerance());
                r.distance = region.value(QStringLiteral("distance")).toDouble(1);
                r.count = region.value(QStringLiteral("count")).toInt(1);
                const auto a = pointFrom(region.value(QStringLiteral("corner_a"))), b = pointFrom(region.value(QStringLiteral("corner_b")));
                if (a && b) {
                    r.box = ON_BoundingBox(*a, *a);
                    r.box.Set(*b, true);
                }
                if (auto pl = pointFrom(region.value(QStringLiteral("plane_z")))) r.plane = ON_Plane(*pl, ON_3dVector::ZAxis);
                std::vector<int> chosen;
                std::string why;
                if (!pk::regionIndices(pts, r, chosen, why)) return fail(QString::fromStdString(why));
                for (int i : chosen) pk::addPick(given, pk::pickOf(cs[size_t(i)]));
            }
            std::vector<pk::Pick> picks = mode == u"set" || req.value(QStringLiteral("clear")).toBool() ? std::vector<pk::Pick>{} : pk::readPicks(n->prop(pk::kPicksProp));
            if (mode == u"remove") {
                std::vector<pk::Pick> kept;
                for (const auto& p : picks) {
                    bool drop = false;
                    for (const auto& q : given) drop = drop || pk::samePlace(p, q);
                    if (!drop) kept.push_back(p);
                }
                picks = std::move(kept);
            } else {
                for (const auto& p : given) pk::addPick(picks, p);
            }
            const std::string text = picks.empty() ? std::string() : pk::writePicks(picks);
            if (!ed->edit(qtr("Pick Points"), [&] { g.setProp(id, pk::kPicksProp, text); })) return fail(QStringLiteral("Busy computing."));
            if (bad) out["left_out"] = bad;
        }
        return answer(out);
    }
    // op=pickmode (the control channel only): action=start|click|box|finish|cancel|status. click: at=[x,y,z] (a world
    // point, clicked where it shows in the viewport) or px=[x,y]; shift / ctrl. box: from=[x,y,z] to=[x,y,z].
    if (op == u"pickmode") {
        const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("status"));
        if (action == u"start") {
            if (!n) return fail(QStringLiteral("No such node."));
            if (!c->start(id)) return fail(QStringLiteral("Not a Pick Points node."));
        } else if (action == u"finish") {
            c->finish();
            settle();
        } else if (action == u"cancel") {
            c->cancel();
        } else if (action == u"click" || action == u"box") {
            if (!c->active()) return fail(QStringLiteral("The pick mode is not on (action=start id=...)."));
            const QString title = req.value(QStringLiteral("viewport")).toString(QStringLiteral("Perspective"));
            ViewportWidget* vp = nullptr;
            for (ViewportWidget* v : m_viewports)
                if (v->title().compare(title, Qt::CaseInsensitive) == 0) vp = v;
            if (!vp) return fail(QStringLiteral("No viewport %1.").arg(title));
            Qt::KeyboardModifiers mods = Qt::NoModifier;
            if (req.value(QStringLiteral("shift")).toBool()) mods |= Qt::ShiftModifier;
            if (req.value(QStringLiteral("ctrl")).toBool()) mods |= Qt::ControlModifier;
            auto screenOf = [&](const char* key) -> std::optional<QPointF> {
                if (auto p = pointFrom(req.value(QLatin1String(key)))) return vp->worldToScreen(*p);
                return std::nullopt;
            };
            auto send = [vp, mods](QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent e(type, pos, vp->mapToGlobal(pos), button, buttons, mods);
                QApplication::sendEvent(vp, &e);
            };
            std::optional<QPointF> a = action == u"click" ? screenOf("at") : screenOf("from");
            if (!a && req.value(QStringLiteral("px")).isArray()) {
                const QJsonArray px = req.value(QStringLiteral("px")).toArray();
                a = QPointF(px.at(0).toDouble(), px.at(1).toDouble());
            }
            if (!a) return fail(QStringLiteral("click takes at=[x,y,z] or px=[x,y]; box takes from= and to=."));
            send(QEvent::MouseButtonPress, *a, Qt::LeftButton, Qt::LeftButton);
            QPointF end = *a;
            if (action == u"box") {
                const auto b = screenOf("to");
                if (!b) return fail(QStringLiteral("box takes to=[x,y,z]."));
                end = *b;
                for (int i = 1; i <= 8; ++i) send(QEvent::MouseMove, *a + (end - *a) * (i / 8.0), Qt::NoButton, Qt::LeftButton);
            }
            send(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
            for (ViewportWidget* v : m_viewports) v->repaint();
        }
        QJsonObject out{{"ok", true}, {"active", c->active()}, {"node", qint64(c->node())}};
        QJsonArray pts;
        for (const ON_3dPoint& p : c->pickedPoints()) pts.append(xyz(p));
        out["picked"] = pts;
        out["candidates"] = int(c->candidates().size());
        if (n && !c->active()) {
            const auto picks = pk::readPicks(g.node(id) ? g.node(id)->prop(pk::kPicksProp) : std::string());
            out["kept"] = int(picks.size());
        }
        return out;
    }
    return fail(QStringLiteral("Unknown pick op."));
}
