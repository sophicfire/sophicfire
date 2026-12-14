// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Live Solver in the NodeEditor (NodePhysicsUi.h; docs/commands/physics_nodes.md).
#include "NodePhysicsUi.h"

#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "Language.h"
#include "NodeEditor.h"
#include "core/nodes/Physics.h"

using namespace dn::nodes;
namespace ph = dn::nodes::physics;

namespace {

constexpr const char* kLive = "phys.live";

bool playsNow(const Data& d)
{
    if (d.empty()) return false;
    const auto v = convert(d[0], Type::Boolean);
    return v && v->asBoolean() && *v->asBoolean();
}

// The live solvers that should step again: playing, and still moving or held by the grab.
std::vector<NodeId> moving(const Graph& g)
{
    std::vector<NodeId> out;
    for (const Node& n : g.nodes()) {
        if (n.kind != kLive || n.bypass) continue;
        for (const ph::Live* l : ph::livesOf(n.id))
            if (l->playing && (!l->solver.atRest() || l->solver.held() >= 0)) {
                out.push_back(n.id);
                break;
            }
    }
    return out;
}

QString progressText(NodeId id)
{
    int iterations = 0, particles = 0;
    double energy = 0;
    bool rest = true, playing = false;
    for (const ph::Live* l : ph::livesOf(id)) {
        iterations = std::max(iterations, l->solver.iterations());
        particles += int(l->solver.positions().size());
        energy += l->solver.energy();
        rest = rest && l->solver.atRest();
        playing = playing || l->playing;
    }
    if (!particles) return qtr("Not started.");
    const QString state = rest ? qtr("at rest") : (playing ? qtr("moving") : qtr("paused"));
    return qtr("%1 particles, %2 iterations, energy %3, %4", particles, iterations, QString::number(energy, 'g', 4), state);
}

}  // namespace

bool physicsPlaying(const Graph& graph) { return !moving(graph).empty(); }

bool livePlayOn(NodeEditorWindow* editor, NodeId id) { return playsNow(editor->graph().inputData(id, "Play")); }

void liveTogglePlay(NodeEditorWindow* editor, NodeId id)
{
    const bool on = livePlayOn(editor, id);
    if (editor->graph().linkInto(id, "Play")) {
        editor->say(qtr("Play is linked to another node: change it there."));
        return;
    }
    editor->edit(on ? qtr("Pause") : qtr("Play"), [&] { editor->graph().setValue(id, "Play", {Value::boolean(!on)}); });
}

void liveReset(NodeEditorWindow* editor, NodeId id)
{
    editor->edit(QString(), [&] {
        ph::forgetLives(id);
        editor->graph().markDirty(id);
    });
}

QString liveProgress(NodeId id) { return progressText(id); }

void addPhysicsRows(NodeEditorWindow* editor, NodeId id, QVBoxLayout* v, QWidget* body)
{
    const Node* n = editor->graph().node(id);
    if (!n || n->kind != kLive) return;
    auto* row = new QHBoxLayout;
    v->addLayout(row);
    auto* play = new QPushButton(body);
    play->setObjectName(QStringLiteral("physicsPlay"));
    auto* reset = new QPushButton(qtr("Reset"), body);
    reset->setObjectName(QStringLiteral("physicsReset"));
    reset->setToolTip(qtr("Back to where the goals' points start (keeps playing if it was)."));
    row->addWidget(play);
    row->addWidget(reset);
    row->addStretch(1);
    auto* status = new QLabel(body);
    status->setObjectName(QStringLiteral("physicsStatus"));
    status->setWordWrap(true);
    v->addWidget(status);
    auto refresh = [editor, id, play, status] {
        const Node* x = editor->graph().node(id);
        if (!x) return;
        const bool on = playsNow(editor->graph().inputData(id, "Play"));
        play->setText(on ? qtr("Pause") : qtr("Play"));
        play->setToolTip(on ? qtr("Stops the solver where it is.") : qtr("Steps the solver every frame and shows it moving in the viewports."));
        status->setText(progressText(id));
    };
    refresh();
    QObject::connect(play, &QPushButton::clicked, body, [editor, id, refresh] {
        liveTogglePlay(editor, id);
        refresh();
    });
    QObject::connect(reset, &QPushButton::clicked, body, [editor, id, refresh] {
        liveReset(editor, id);
        refresh();
    });
    // The line on how far it has got, kept up to date while the panel shows this node.
    auto* timer = new QTimer(body);
    QObject::connect(timer, &QTimer::timeout, body, refresh);
    timer->start(250);
}

void physicsAfterCompute(NodeEditorWindow* editor)
{
    if (moving(editor->graph()).empty()) return;
    auto* timer = editor->findChild<QTimer*>(QStringLiteral("physicsFrames"));
    if (!timer) {
        timer = new QTimer(editor);
        timer->setObjectName(QStringLiteral("physicsFrames"));
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, editor, [editor] {
            const std::vector<NodeId> due = moving(editor->graph());
            if (due.empty()) return;
            // Not an undo step and not a change of the graph: only these nodes (and what is downstream) run again.
            editor->edit(QString(), [&] {
                for (NodeId id : due) editor->graph().markDirty(id);
            });
        });
    }
    if (!timer->isActive()) timer->start(16);
}

QJsonObject physicsControl(NodeEditorWindow* editor, const QJsonObject& req)
{
    const NodeId id = NodeId(req.value(QStringLiteral("id")).toVariant().toULongLong());
    const Node* n = editor->graph().node(id);
    if (!n || n->kind != kLive) return {{"error", QStringLiteral("Not a Live Solver node.")}};
    const QString action = req.value(QStringLiteral("action")).toString();
    if (action == u"play" || action == u"pause") {
        editor->edit(action == u"play" ? qtr("Play") : qtr("Pause"), [&] { editor->graph().setValue(id, "Play", {Value::boolean(action == u"play")}); });
        return {};
    }
    if (action == u"reset") {
        editor->edit(QString(), [&] {
            ph::forgetLives(id);
            editor->graph().markDirty(id);
        });
        return {};
    }
    const std::vector<ph::Live*> lives = ph::livesOf(id);
    // Card 72D: a point given as [x, y, z] (or x= y= z= for the target, as before).
    auto pointArg = [&](const char* key, ON_3dPoint& p) {
        const QJsonArray a = req.value(QLatin1String(key)).toArray();
        if (a.size() != 3) return false;
        p = ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
        return true;
    };
    QString stoppedBy;
    long long stepped = 0;
    if (action == u"grab" || action == u"release" || action == u"step") {
        if (lives.empty()) return {{"error", QStringLiteral("The solver has not run yet.")}};
        ph::Solver& s = lives.front()->solver;
        if (action == u"release") {
            if (req.contains(QStringLiteral("index"))) s.releaseGrab(req.value(QStringLiteral("index")).toInt());
            else s.release();
        } else if (action == u"grab") {
            // The particle by number, or the one nearest a point (near=[x,y,z]); the hand pulls it to target=[x,y,z].
            int i = req.contains(QStringLiteral("particle")) ? req.value(QStringLiteral("particle")).toVariant().toInt() : -1;
            ON_3dPoint near;
            if (i < 0 && pointArg("near", near)) {
                double best = ON_DBL_MAX;
                for (size_t k = 0; k < s.positions().size(); ++k)
                    if (const double d = s.positions()[k].DistanceTo(near); d < best) best = d, i = int(k);
            }
            if (i < 0 || i >= int(s.positions().size())) return {{"error", QStringLiteral("No such particle (give particle=i or near=[x,y,z]).")}};
            ON_3dPoint target;
            if (!pointArg("target", target))
                target = ON_3dPoint(req.value(QStringLiteral("x")).toVariant().toDouble(), req.value(QStringLiteral("y")).toVariant().toDouble(),
                                    req.value(QStringLiteral("z")).toVariant().toDouble());
            if (req.value(QStringLiteral("keep")).toBool()) s.grab(i, target);  // another hand; the others stay
            else s.hold(i, target);
        }
        // Card 72D: run N steps now (also right after a grab, steps= given), whether it plays or not.
        if (action == u"step" || req.contains(QStringLiteral("steps"))) {
            ph::RunLimit limit;
            limit.steps = std::clamp<long long>(req.value(QStringLiteral("steps")).toVariant().toLongLong(), 1, 1000000);
            if (!req.contains(QStringLiteral("steps"))) limit.steps = 100;
            limit.seconds = req.contains(QStringLiteral("seconds")) ? std::max(req.value(QStringLiteral("seconds")).toDouble(), 0.0) : 30.0;
            const ph::RunReport r = s.solve(limit);
            stoppedBy = QString::fromStdString(r.stoppedBy);
            stepped = r.iterations;
            editor->edit(QString(), [&] { editor->graph().markDirty(id); });
        }
        physicsAfterCompute(editor);
    }
    QJsonObject o{{"text", progressText(id)}, {"playing", physicsPlaying(editor->graph())}};
    if (!stoppedBy.isEmpty()) o["stopped_by"] = stoppedBy, o["steps_run"] = qint64(stepped);
    if (!lives.empty()) {
        const ph::Solver& s = lives.front()->solver;
        // Card 72D: each kind of goal's residual, the worst, and the hands holding particles.
        QJsonArray res;
        double worst = 0;
        for (const ph::Residual& r : s.residuals()) {
            res.append(QJsonObject{{"kind", QString::fromStdString(r.kind)}, {"goals", r.goals}, {"max", r.max}, {"mean", r.mean}});
            worst = std::max(worst, r.max);
        }
        o["residuals"] = res;
        o["worst_residual"] = worst;
        QJsonArray hands;
        for (const ph::Grab& g : s.grabs()) {
            const ON_3dPoint at = s.positions()[size_t(g.particle)];
            hands.append(QJsonObject{{"particle", g.particle}, {"target", QJsonArray{g.target.x, g.target.y, g.target.z}}, {"at", QJsonArray{at.x, at.y, at.z}}});
        }
        o["grabs"] = hands;
        o["iterations"] = s.iterations();
        o["energy"] = s.energy();
        o["particles"] = int(s.positions().size());
        o["atRest"] = s.atRest();
        o["held"] = s.held();
        double lowest = 1e300, highest = -1e300;
        for (const ON_3dPoint& p : s.positions()) lowest = std::min(lowest, p.z), highest = std::max(highest, p.z);
        o["lowestZ"] = lowest;
        o["highestZ"] = highest;
    }
    return o;
}
