// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72B (docs/commands/batch72_node_ecosystem.md, "72B 循环和状态"): the node editor's loops on the window's side.
//   loopStoryboardRequest nodes op=loop_storyboard id= [stream=A] [limit=8] [replace=true] [show=true]: the rounds a Loop
//                         End kept, each drawn from one view (the round's geometry as the node preview, the model as it
//                         is), made into the storyboard's frames (card 39X2), one undo step.
//   loopRoundRequest      nodes op=loop_round [id=] round=r (card 77J): the nodes inside the loop show round r (0: the
//                         first, as before); answers each inside node's first values at that round.
#include "MainWindow.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <algorithm>
#include <cmath>

#include "Language.h"
#include "NodeEditor.h"
#include "StrategyBoard.h"
#include "ViewportWidget.h"
#include "core/LoopStoryboard.h"
#include "core/Meshing.h"
#include "core/nodes/Json.h"
#include "core/nodes/LoopPair.h"
#include "core/nodes/NodeRefs.h"

namespace {

QJsonObject loopFail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

// One round's values as a node preview: curves and edges as lines, surfaces and meshes shaded, points as dots.
dn::Preview roundPreview(const dn::nodes::Data& values, ON_BoundingBox& box, QString& what)
{
    dn::Preview pv;
    dn::PreviewMarks lines, edges;
    lines.color = ON_Color(20, 20, 20);
    lines.width = 2.0f;
    edges.color = ON_Color(60, 60, 60);
    edges.width = 1.2f;
    static const dn::DisplayPrecision coarse{dn::MeshPrecision::Coarse};
    int curves = 0, solids = 0, points = 0, numbers = 0;
    for (const dn::nodes::Value& v : values) {
        const auto* gp = v.asGeometry();
        if (!gp || !*gp) {
            if (v.type() == dn::nodes::Type::Point)
                if (const auto c = dn::nodes::convert(v, dn::nodes::Type::Point); c && c->asPoint()) {
                    lines.dots.push_back(*c->asPoint());
                    box.Set(*c->asPoint(), true);
                    ++points;
                    continue;
                }
            ++numbers;
            continue;
        }
        const std::shared_ptr<const ON_Geometry>& geo = *gp;
        box.Union(geo->BoundingBox());
        if (const auto* c = ON_Curve::Cast(geo.get())) {
            lines.curves.push_back(std::shared_ptr<const ON_Curve>(geo, c));
            ++curves;
            continue;
        }
        if (const auto* p = ON_Point::Cast(geo.get())) {
            lines.dots.push_back(p->point);
            ++points;
            continue;
        }
        if (auto mesh = dn::cachedMesh(geo, &coarse)) pv.meshes.push_back({std::move(mesh), ON_Color(196, 200, 206)});
        std::shared_ptr<const ON_Brep> b(geo, ON_Brep::Cast(geo.get()));
        if (b)
            for (int i = 0; i < b->m_E.Count(); ++i) edges.curves.push_back(std::shared_ptr<const ON_Curve>(b, &b->m_E[i]));
        ++solids;
    }
    if (!edges.curves.empty()) pv.marks.push_back(std::move(edges));
    if (!lines.curves.empty() || !lines.dots.empty()) pv.marks.push_back(std::move(lines));
    QStringList parts;
    if (curves) parts << QStringLiteral("%1 curve%2").arg(curves).arg(curves == 1 ? "" : "s");
    if (solids) parts << QStringLiteral("%1 surface or mesh%2").arg(solids).arg(solids == 1 ? "" : "es");
    if (points) parts << QStringLiteral("%1 point%2").arg(points).arg(points == 1 ? "" : "s");
    if (numbers) parts << QStringLiteral("%1 other value%2").arg(numbers).arg(numbers == 1 ? "" : "s");
    what = parts.join(QStringLiteral(", "));
    return pv;
}

}  // namespace

QJsonObject MainWindow::loopStoryboardRequest(const QJsonObject& req)
{
    using namespace dn::nodes;
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) return loopFail(QStringLiteral("The node editor is not open: there is no loop (nodes op=open)."));
    // Wait for the graph to be computed (at most wait_s, 60 s by default).
    QElapsedTimer waited;
    waited.start();
    const double waitS = std::clamp(req.value(QStringLiteral("wait_s")).toDouble(60), 0.0, 600.0);
    while (ed->computing() && waited.elapsed() < qint64(waitS * 1000)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(2);
    }
    if (ed->computing()) return loopFail(QStringLiteral("The graph is still computing after %1 s: try again (or nodes op=stop).").arg(waitS));
    const Graph& g = ed->graph();
    NodeId id = 0;
    if (req.contains(QStringLiteral("id"))) {
        const QJsonValue v = req.value(QStringLiteral("id"));
        std::string why;
        id = resolveNodeRef(g, v.isString() ? v.toString().toStdString() : std::to_string(v.toVariant().toLongLong()), &why);
        if (!id) return loopFail(QStringLiteral("loop_storyboard id: %1").arg(QString::fromStdString(why)));
    } else {
        int ends = 0;
        for (const Node& n : g.nodes())
            if (isLoopEndKey(n.kind)) id = n.id, ++ends;
        if (ends != 1) return loopFail(QStringLiteral("loop_storyboard: give id= (the Loop End): the graph has %1 Loop Ends.").arg(ends));
    }
    const Node* end = g.node(id);
    if (!end || !isLoopEndKey(end->kind)) return loopFail(QStringLiteral("loop_storyboard: node %1 is not a Loop End.").arg(qint64(id)));
    const QString streamName = req.value(QStringLiteral("stream")).toString(QStringLiteral("A")).trimmed().toUpper();
    const int stream = streamName.size() == 1 ? streamName[0].unicode() - u'A' : -1;
    std::string why;
    const std::vector<Data> rounds = keptRounds(g, id, stream, &why);
    if (rounds.empty())
        return loopFail(QStringLiteral("loop_storyboard: %1 (nodes op=set id=%2 port=Keep value=true keeps them).").arg(QString::fromStdString(why)).arg(qint64(id)));
    const int most = std::clamp(req.value(QStringLiteral("limit")).toInt(req.value(QStringLiteral("frames")).toInt(8)), 2, 24);
    const std::vector<int> chosen = dn::board::loopFrameRounds(int(rounds.size()), most);
    const dn::board::Board had = storyboard();
    if ((!had.frames.empty() || !had.lines.empty()) && !req.value(QStringLiteral("replace")).toBool())
        return loopFail(QStringLiteral("The storyboard already has %1 frames: replace=true puts the loop's rounds in their place (one undo step).")
                            .arg(had.frames.size()));

    // One view for every round: the perspective view turned to see all the chosen rounds from the south-west, above.
    ViewportWidget* vp = activeViewport();
    for (ViewportWidget* v : m_viewports)
        if (v->view() == ViewportWidget::View::Perspective) vp = v;
    if (!vp) return loopFail(QStringLiteral("No view to draw the rounds in."));
    std::vector<dn::Preview> previews;
    std::vector<QString> whats;
    ON_BoundingBox all;
    for (int r : chosen) {
        QString what;
        previews.push_back(roundPreview(rounds[size_t(r)], all, what));
        whats.push_back(what);
    }
    if (!all.IsValid()) return loopFail(QStringLiteral("The kept rounds hold no geometry to draw (stream %1).").arg(streamName));
    const ON_3dPoint mid = all.Center();
    const double diag = std::max(all.Diagonal().Length(), 1e-6);
    ON_3dVector dir(-1, -1.15, 0.9);
    dir.Unitize();
    const double lens = 50;
    const ON_3dPoint eye = mid + dir * (diag * 1.9);
    const QJsonObject cam{{"eye", QJsonArray{eye.x, eye.y, eye.z}}, {"target", QJsonArray{mid.x, mid.y, mid.z}}, {"lens", lens}, {"up", QJsonArray{0, 0, 1}}};
    const auto was = vp->viewState();
    const QString camWhy = setCameraFromRequest(vp, cam);
    if (!camWhy.isEmpty()) {
        vp->setViewState(was);
        return loopFail(QStringLiteral("camera: %1").arg(camWhy));
    }
    const int width = std::clamp(req.value(QStringLiteral("width")).toInt(480), 160, 1600);
    const int height = std::clamp(req.value(QStringLiteral("height")).toInt(320), 120, 1200);
    std::vector<dn::board::RoundShot> shots;
    QString failed;
    for (size_t i = 0; i < chosen.size(); ++i) {
        const auto wires = ViewportWidget::nodePreviewWires(previews[i]);
        vp->setNodePreview(previews[i], wires);
        ViewportWidget::CaptureOptions o;
        o.width = width, o.height = height, o.hideSelection = true;
        QString cwhy;
        const QImage shot = vp->capture(o, &cwhy);
        if (shot.isNull()) {
            failed = cwhy;
            break;
        }
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        shot.save(&buf, "PNG");
        shots.push_back({chosen[i], png.toStdString(), whats[i].toStdString()});
    }
    vp->setViewState(was);
    nodesPreviewChanged();  // the graph's own preview back
    if (!failed.isEmpty()) return loopFail(QStringLiteral("A round could not be drawn: %1").arg(failed));
    const QString name = QString::fromStdString(end->prop("name").empty() ? "Loop End " + std::to_string(id) : end->prop("name"));
    auto camCore = dn::json::parse(QJsonDocument(cam).toJson(QJsonDocument::Compact).toStdString());
    const dn::board::Board b = dn::board::loopBoard(name.toStdString(), shots, camCore ? *camCore : dn::json::Value());
    {
        const std::string step = qtr("Storyboard: the rounds of %1", name).toStdString();
        const bool own = !m_doc.recording();
        if (own) m_doc.beginUndo(step);
        keepStoryboard(b, step);
        if (own) m_doc.endUndo();
    }
    if (m_storyboard) m_storyboard->setBoard(b);
    else if (req.value(QStringLiteral("show")).toBool(true)) showStoryboardLater();
    say(qtr("Storyboard: %1 frames from the rounds of %2.", QString::number(shots.size()), name));
    QJsonArray frames;
    for (size_t i = 0; i < shots.size(); ++i)
        frames.append(QStringLiteral("frame %1: round %2 (%3)").arg(i).arg(shots[i].round).arg(whats[i].isEmpty() ? QStringLiteral("nothing drawn") : whats[i]));
    return {{"ok", true},
            {"loop_end", qint64(id)},
            {"rounds_kept", int(rounds.size())},
            {"frames", frames},
            {"shot", QStringLiteral("%1 x %2").arg(width).arg(height)},
            {"next", QStringLiteral("storyboard op=get reads the board; the storyboard window shows the pictures (View > Storyboard).")}};
}

// Card 77J: which round a loop's inside shows (LoopPair.h, setLoopShow), one undo step; the inside's values answered.
QJsonObject MainWindow::loopRoundRequest(const QJsonObject& req)
{
    using namespace dn::nodes;
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) return loopFail(QStringLiteral("The node editor is not open: there is no loop (nodes op=open)."));
    Graph& g = ed->graph();
    NodeId id = 0;
    if (req.contains(QStringLiteral("id"))) {
        const QJsonValue v = req.value(QStringLiteral("id"));
        std::string why;
        id = resolveNodeRef(g, v.isString() ? v.toString().toStdString() : std::to_string(v.toVariant().toLongLong()), &why);
        if (!id) return loopFail(QStringLiteral("loop_round id: %1").arg(QString::fromStdString(why)));
    } else {
        int ends = 0;
        for (const Node& n : g.nodes())
            if (isLoopEndKey(n.kind)) id = n.id, ++ends;
        if (ends != 1) return loopFail(QStringLiteral("loop_round: give id= (the Loop End): the graph has %1 Loop Ends.").arg(ends));
    }
    const Node* end = g.node(id);
    if (!end || !isLoopEndKey(end->kind)) return loopFail(QStringLiteral("loop_round: node %1 is not a Loop End.").arg(qint64(id)));
    if (!req.contains(QStringLiteral("round"))) return loopFail(QStringLiteral("loop_round: give round= (0 is the first round, as without it)."));
    const long long round = std::max<long long>(0, req.value(QStringLiteral("round")).toVariant().toLongLong());
    // The loop computed again with it (waiting at most wait_s, 60 s by default, for a pass under way first).
    QElapsedTimer waited;
    waited.start();
    const double waitS = std::clamp(req.value(QStringLiteral("wait_s")).toDouble(60), 0.0, 600.0);
    auto settle = [&] {
        do {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        } while ((ed->computing() || ed->graph().anyDirty()) && waited.elapsed() < qint64(waitS * 1000));
    };
    settle();
    if (!ed->edit(qtr("Show Round"), [&] { setLoopShow(ed->graph(), id, round); }))
        return loopFail(QStringLiteral("The graph is still computing after %1 s: try again (or nodes op=stop).").arg(waitS));
    settle();
    const Graph& now = ed->graph();
    const LoopRegion reg = loopRegion(now, id);
    QJsonArray inside;
    for (NodeId n : reg.inside) {
        const NodeState* st = now.state(n);
        const NodeKind* k = now.kindOf(n);
        QJsonObject o{{"id", qint64(n)}, {"kind", QString::fromStdString(now.node(n)->kind)}};
        if (st && k && !st->outputs.empty()) {
            QJsonArray first;
            for (size_t i = 0; i < st->outputs[0].size() && i < 6; ++i) first.append(QString::fromStdString(toText(st->outputs[0][i])));
            o["first_output"] = QString::fromStdString(k->outputs.empty() ? std::string() : k->outputs[0].name);
            o["values"] = first;
        }
        inside.append(o);
    }
    QJsonObject r{{"ok", true}, {"id", qint64(id)}, {"round", round}, {"inside", inside}};
    if (const auto lines = loopLines(now); !lines.empty()) {
        QJsonArray l;
        for (const auto& s : lines) l.append(QString::fromStdString(s));
        r["loops"] = l;
    }
    if (const NodeState* es = now.state(id))
        for (const auto& w : es->warnings)
            if (w.find("to show") != std::string::npos) r["warning"] = QString::fromStdString(w);
    return r;
}
