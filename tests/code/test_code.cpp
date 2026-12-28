// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): run_code on a document of its own (CoreHost). The sandbox (no file, network,
// process or module access; commands that work with files refused), the time limit, the memory and size guards, the
// whole script as one undo step and taken back whole on an error, a dry run, the error's line, parameters and the
// tag a saved script's run puts on what it made, and every example of describe_script_api that does not need DNURBS's
// window (those are run live: tests/mcp/test_code_live.py).
#include <QCoreApplication>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <signal.h>
#include <unistd.h>
#include <string>

#include "code/CodeApi.h"
#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"  // card 38A: the JavaScript script node
#include "core/nodes/NodeFile.h"   // card 39D: the brick wall graphs
#include "core/nodes/ScriptNode.h"
#include "../testing.h"
#include "../timing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text, double seconds = 30)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.seconds = seconds;
        o.summary = QStringLiteral("test");
        return dn::code::runCode(host, o);
    }
};

bool has(const QString& s, const char* part) { return s.contains(QString::fromUtf8(part)); }
QString json(const QJsonValue& v)
{
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact));
}
void show(const dn::code::RunResult& r)
{
    std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData());
}

}  // namespace

// Nothing outside the model: no file, network, process, timer or module objects; import refused; file commands refused.
TEST(code_sandbox_has_no_way_out)
{
    Session s;
    auto r = s.code(QStringLiteral("return [typeof XMLHttpRequest, typeof require, typeof Qt, typeof process, typeof setTimeout, "
                                   "typeof readFile, typeof fetch, typeof __dnHost, typeof gc, typeof WebSocket];"));
    CHECK(r.ok);
    for (const auto& v : r.returned.toArray()) CHECK(v.toString() == u"undefined");
    if (!r.ok) show(r);
    r = s.code(QStringLiteral("return import('file:///etc/hosts');"));
    CHECK(!r.ok && has(r.error, "import is not available"));
    r = s.code(QStringLiteral("const m = 'imp' + 'ort'; return eval(m + \"('file:///etc/hosts')\");"));
    CHECK(!r.ok || r.returned.toString().isEmpty());
    if (r.ok) std::printf("    eval import gave: %s\n", json(r.returned).toUtf8().constData());
    for (const char* line : {"Export /tmp/dnurbs_code_test.3dm", "Save", "SaveAs /tmp/x.3dm", "Open /etc/hosts", "Import /tmp/a.obj",
                             "ReadCommandFile /tmp/x.txt", "RunPythonScript", "Hyperlink", "-Export /tmp/y.3dm"}) {
        r = s.code(QStringLiteral("dn.command(%1);").arg(json(QString::fromUtf8(line)).mid(1).chopped(1)));
        CHECK(!r.ok);
        CHECK(has(r.error, "files") || has(r.error, "not offered"));
        if (r.ok) std::printf("    %s ran\n", line);
    }
    CHECK(!QFile::exists(QStringLiteral("/tmp/dnurbs_code_test.3dm")));
    // dn itself cannot be changed by the script.
    r = s.code(QStringLiteral("'use strict'; dn.box = 5; return 1;"));
    CHECK(!r.ok);
}

// The time limit interrupts a script that does not end; the model is as it was.
TEST(code_time_limit)
{
    Session s;
    QElapsedTimer t;
    t.start();
    auto r = s.code(QStringLiteral("dn.box([0,0,0],[1,1,1]);\nwhile (true) {}"), 1.0);
    CHECK(!r.ok && has(r.error, "time limit"));
    CHECK(t.elapsed() < testing::loadScaled(4) * 1000);
    CHECK(s.doc.objects().empty());
    CHECK(!s.doc.canUndo());
    // A loop of calls stops at the limit too.
    r = s.code(QStringLiteral("for (;;) dn.point(1, 2, 3);"), 0.5);
    CHECK(!r.ok && has(r.error, "time limit"));
}

// The memory guard stops a script whose memory runs away; the size guard one that makes too much.
TEST(code_memory_and_size_guards)
{
    Session s;
    dn::code::RunOptions o;
    o.code = QStringLiteral("const a = []; for (;;) a.push(new Array(200000).fill(1.5));");
    o.memoryMb = 150;
    o.seconds = 20;
    QElapsedTimer t;
    t.start();
    auto r = dn::code::runCode(s.host, o);
    CHECK(!r.ok && (has(r.error, "memory") || has(r.error, "RangeError") || has(r.error, "out of memory")));
    if (r.ok || !has(r.error, "memory")) std::printf("    memory: %s\n", r.error.toUtf8().constData());
    CHECK(t.elapsed() < testing::loadScaled(15) * 1000);
    o = {};
    o.code = QStringLiteral("for (let i = 0; i < 20; i++) dn.points([[i, 0, 0]]);");
    o.maxObjects = 5;
    r = dn::code::runCode(s.host, o);
    CHECK(!r.ok && has(r.error, "more than 5 objects"));
    CHECK(s.doc.objects().empty());
    o.maxObjects = 5000;
    o.maxPoints = 1000;
    o.code = QStringLiteral("const g = []; for (let i = 0; i < 40; i++) { const row = []; for (let j = 0; j < 40; j++) row.push([i, j, 0]); g.push(row); } dn.surface(g);");
    r = dn::code::runCode(s.host, o);
    CHECK(!r.ok && has(r.error, "control points"));
}

// One undo step; an error takes the whole script back; a dry run changes nothing; the error's line.
TEST(code_one_undo_step_and_rollback)
{
    Session s;
    s.code(QStringLiteral("dn.box([100,0,0],[110,10,10]);"));
    CHECK(s.doc.objects().size() == 1);
    const size_t undo0 = s.doc.undoCount();
    auto r = s.code(QStringLiteral("const a = dn.box([0,0,0],[10,10,10]);\nconst b = dn.sphere([20,0,0], 5);\ndn.move([a, b], [0, 0, 5]);\nreturn a.id;"));
    CHECK(r.ok);
    if (!r.ok) show(r);
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.undoCount() == undo0 + 1);
    CHECK(r.made.size() == 2);
    CHECK(r.undo.startsWith(QStringLiteral("[AI] code")));
    CHECK(r.returned.toInteger() == r.made[0].toObject().value(QStringLiteral("id")).toInteger());
    CHECK(r.made[0].toObject().value(QStringLiteral("closed")).toBool());
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == 1);
    CHECK(s.doc.redo());
    CHECK(s.doc.objects().size() == 3);
    // An error on line 3, after two objects were made: all taken back, nothing to undo.
    const size_t undo1 = s.doc.undoCount();
    r = s.code(QStringLiteral("dn.box([0,0,50],[10,10,60]);\ndn.sphere([0,0,90], 4);\nthrow new Error('stop here');\n"));
    CHECK(!r.ok && r.line == 3 && has(r.error, "stop here"));
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.undoCount() == undo1);
    // A failing dn call is the script's error with its line.
    r = s.code(QStringLiteral("const b = dn.box([0,0,0],[10,10,10]);\n\ndn.fillet(b, [999], 1);"));
    CHECK(!r.ok && r.line == 3);
    if (r.line != 3) show(r);
    CHECK(s.doc.objects().size() == 3);
    // A syntax error: told with its line, nothing done.
    r = s.code(QStringLiteral("let a = 1;\nlet b = ;\n"));
    CHECK(!r.ok && has(r.error, "SyntaxError"));
    // A dry run: it works, and the model is as it was.
    dn::code::RunOptions o;
    o.code = QStringLiteral("for (let i = 0; i < 4; i++) dn.box([i * 20, 0, 0], [i * 20 + 10, 10, 10]);");
    o.dryRun = true;
    r = dn::code::runCode(s.host, o);
    CHECK(r.ok && r.dryRun && r.made.size() == 4 && r.undo.isEmpty());
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.undoCount() == undo1);
    // print and return in the answer.
    r = s.code(QStringLiteral("print('a', 1, {b: 2});\nconsole.log('c');\nreturn {n: 3};"));
    CHECK(r.ok && r.printed.size() == 2 && r.printed[0] == u"a 1 {\"b\":2}" && r.returned.toObject().value(QStringLiteral("n")).toInt() == 3);
    const QString text = dn::code::runResultText(r);
    CHECK(has(text, "printed:") && has(text, "returned: {\"n\":3}"));
}

// A command left waiting is an error and is cancelled; inputs given step by step.
TEST(code_commands_and_inputs)
{
    Session s;
    auto r = s.code(QStringLiteral("dn.command('Box 0,0,0 10,10,0');"));
    CHECK(!r.ok && has(r.error, "still waiting"));
    CHECK(!s.run.active());
    CHECK(s.doc.objects().empty());
    r = s.code(QStringLiteral("const c = dn.circle([0,0,0], 5);\nconst e = dn.command('ExtrudeCrv Solid=Yes', {select: c}, 'Enter', 12);\nreturn dn.get(e).closed;"));
    CHECK(r.ok && r.returned.toBool());
    if (!r.ok) show(r);
    r = s.code(QStringLiteral("dn.command('NoSuchCommand 1 2');"));
    CHECK(!r.ok);
}

// Parameters reach the script as params; a tagged run marks what it made; the objects to replace go first.
TEST(code_params_tag_replace)
{
    Session s;
    dn::code::RunOptions o;
    o.code = QStringLiteral("for (let i = 0; i < params.count; i++) dn.box([i * 20, 0, 0], [i * 20 + 10, 10, params.h]);");
    o.params = QJsonObject{{"count", 3}, {"h", 30}};
    o.tag = QStringLiteral("code:row");
    auto r = dn::code::runCode(s.host, o);
    CHECK(r.ok && s.doc.objects().size() == 3);
    std::vector<std::uint64_t> last;
    for (const auto& ob : s.doc.objects()) {
        CHECK(ob.tags.size() == 1 && ob.tags[0] == "code:row");
        last.push_back(ob.id);
    }
    o.params = QJsonObject{{"count", 5}, {"h", 12}};
    o.replace = last;
    r = dn::code::runCode(s.host, o);
    CHECK(r.ok && s.doc.objects().size() == 5 && r.made.size() == 5);
    CHECK(r.made[0].toObject().value(QStringLiteral("size")).toArray().at(2).toDouble() == 12);
    CHECK(s.doc.undo());  // the rerun is one step: the first run's three are back
    CHECK(s.doc.objects().size() == 3);
}

// Every example of describe_script_api runs (those needing the window: in the live test).
TEST(code_every_example_runs)
{
    int ran = 0, failedExamples = 0;
    for (const auto& f : dn::code::apiFunctions()) {
        if (f.window) continue;
        if (qEnvironmentVariableIsSet("DNURBS_CODE_TRACE")) {  // which one, before it runs (a crash says nothing else)
            std::printf("  example dn.%s ...\n", f.name);
            std::fflush(stdout);
        }
        Session s;
        auto r = s.code(QString::fromUtf8(f.example));
        ++ran;
        if (!r.ok) {
            ++failedExamples;
            std::printf("  example dn.%s failed: line %d: %s\n", f.name, r.line, r.error.toUtf8().constData());
            if (!s.said.empty()) std::printf("    said: %s\n", s.said.substr(s.said.size() > 600 ? s.said.size() - 600 : 0).c_str());
        }
        CHECK(r.ok);
    }
    std::printf("  %d examples ran, %d failed\n", ran, failedExamples);
    CHECK(ran > 50);
    // describe_script_api: one by name, a search, the overview.
    CHECK(has(dn::code::describeScriptApi(QStringLiteral("dn.box"), {}), "Example"));
    CHECK(has(dn::code::describeScriptApi(QStringLiteral("sub"), {}), "dn.add"));
    CHECK(has(dn::code::describeScriptApi({}, QStringLiteral("round edges")), "fillet"));
    CHECK(has(dn::code::describeScriptApi({}, {}), "## transforms"));
}

// What the operations make: sizes, closed solids, the right counts.
TEST(code_results_measured)
{
    Session s;
    auto r = s.code(QStringLiteral(R"(
const plate = dn.box([0, 0, 0], [100, 60, 10]);
const holes = [];
for (const x of [20, 80]) for (const y of [15, 45]) holes.push(dn.cylinder([x, y, -1], 4, 12));
const p = dn.difference(plate, holes);
const posts = dn.array(dn.cylinder([0, 0, 10], 2, 20), 4, [30, 0, 0]);
const ring = dn.arrayPolar(dn.box([40, -1, 0], [44, 1, 4]), 6, {center: [0, 0, 0]});
return {plate: dn.get(p).faces, volume: dn.volume(p), posts: posts.made.length, ring: ring.made.length, box: dn.bbox(p).size};
)"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject v = r.returned.toObject();
    CHECK(v.value(QStringLiteral("posts")).toInt() == 3 && v.value(QStringLiteral("ring")).toInt() == 5);
    const double expect = 100 * 60 * 10 - 4 * M_PI * 16 * 10;
    CHECK(std::abs(v.value(QStringLiteral("volume")).toDouble() - expect) < expect * 1e-3);
    CHECK(v.value(QStringLiteral("box")).toArray().at(0).toDouble() == 100);
}

// The operations make what they say: sizes and kinds of their results.
TEST(code_operations_measured)
{
    Session s;
    auto r = s.code(QStringLiteral(R"(
const out = {};
const sz = (x) => dn.get(x).size.map(v => Math.round(v * 1000) / 1000);
out.slanted = sz(dn.extrude(dn.circle([100, 0, 0], 10), [20, 0, 40]));
out.slantedClosed = dn.get(dn.extrude(dn.circle([300, 0, 0], 10), [0, 0, 40])).closed;
out.loft = sz(dn.loft([dn.circle([0, 0, 0], 30), dn.circle([0, 0, 40], 20), dn.circle([0, 0, 80], 30)]));
out.sweep = sz(dn.sweep1(dn.line([500, 0, 0], [500, 0, 100]), [dn.circle([500, 0, 0], 10)]));
out.revolve = sz(dn.revolve(dn.line([620, 0, 0], [620, 0, 30]), [600, 0, 0], [600, 0, 1]));
out.scaled = sz(dn.scale(dn.sphere([0, 0, 0], 10), [2, 1, 1]));
out.turned = sz(dn.rotate(dn.box([0, 0, 0], [40, 10, 10]), 90, {center: [0, 0, 0]}));
out.mirrored = dn.get(dn.mirror(dn.box([10, 0, 0], [20, 10, 10]), [0, 0, 0], [1, 0, 0], {copy: true})).min;
out.nurbs = dn.get(dn.toNurbs(dn.subdBox([0, 0, 0], [40, 40, 40]))).kind;
out.pipe = dn.get(dn.pipe(dn.line([0, 0, 200], [0, 0, 260]), 5)).closed;
out.cone = sz(dn.cone([0, 0, 300], 20, 40));
out.torus = sz(dn.torus([0, 0, 400], 40, 8));
out.cylinderTo = sz(dn.cylinder([0, 0, 500], 5, [30, 0, 500]));
return out;
)"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject v = r.returned.toObject();
    auto size = [&](const char* k) { return json(v.value(QString::fromUtf8(k))); };
    std::printf("    %s\n", json(v).toUtf8().constData());
    CHECK(size("slanted") == u"[40,20,40]");
    CHECK(v.value(QStringLiteral("slantedClosed")).toBool());
    CHECK(size("loft") == u"[60,60,80]");
    CHECK(size("sweep") == u"[20,20,100]");
    CHECK(size("revolve") == u"[40,40,30]");
    CHECK(size("scaled") == u"[40,20,20]");
    CHECK(size("turned") == u"[10,40,10]");
    CHECK(size("mirrored") == u"[-20,0,0]");
    CHECK(v.value(QStringLiteral("nurbs")).toString() == u"Brep");
    CHECK(v.value(QStringLiteral("pipe")).toBool());
    CHECK(size("cone") == u"[40,40,40]");
    CHECK(size("torus") == u"[96,96,16]");
    CHECK(size("cylinderTo") == u"[30,10,10]");
}

// Card 38A, acceptance 3: a JavaScript script node reads a surface (point and normal at (u, v), closest point, an
// isocurve, a length) without Python or Full permission, and makes geometry it gives out.
TEST(code_js_script_node_reads_geometry)
{
    using namespace dn::nodes;
    CHECK(javaScriptAvailable());
    Graph g;
    const NodeId n = g.add(kJsScriptKind, 0, 0);
    CHECK(n && isJsScriptNode(*g.node(n)) && !isPythonScriptNode(*g.node(n)) && isScriptNode(*g.node(n)));
    // The starting node adds x and y.
    g.setValue(n, "x", {Value::number(2)});
    g.setValue(n, "y", {Value::number(3)});
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    auto compute = [&] {
        Evaluator ev(g);
        ev.runAll(ctx);
    };
    compute();
    CHECK(g.state(n)->error.empty());
    CHECK(!g.state(n)->outputs.empty() && g.state(n)->outputs[0].size() == 1 && *convert(g.state(n)->outputs[0][0], Type::Number)->asNumber() == 5);
    // A surface 10 x 10, its far corner 5 up.
    ON_NurbsSurface* srf = ON_NurbsSurface::New(3, false, 2, 2, 2, 2);
    srf->MakeClampedUniformKnotVector(0, 1.0);
    srf->MakeClampedUniformKnotVector(1, 1.0);
    srf->SetCV(0, 0, ON_3dPoint(0, 0, 0));
    srf->SetCV(1, 0, ON_3dPoint(10, 0, 0));
    srf->SetCV(0, 1, ON_3dPoint(0, 10, 0));
    srf->SetCV(1, 1, ON_3dPoint(10, 10, 5));
    ScriptSpec spec = scriptSpecOf(*g.node(n));
    spec.inputs = {{"s", Type::Geometry, false}, {"p", Type::Point, false}};
    spec.outputs = {{"mid", Type::Point, false}, {"up", Type::Vector, false}, {"near", Type::Number, false}, {"iso", Type::Geometry, false},
                    {"len", Type::Number, false}, {"pts", Type::Point, false}};
    spec.code = "const e = dn.surfaceAt(s, 0.5, 0.5, {normalized: true});\n"
                "mid = e.point; up = e.normal;\n"
                "near = dn.closestPoint(s, p).distance;\n"
                "iso = dn.isocurve(s, 'u', 0.5, {normalized: true});\n"
                "len = dn.curveLength(iso);\n"
                "pts = dn.linspace(0, 1, 3).map(function (t) { return dn.surfaceAt(s, t, 0, {normalized: true}).point; });\n"
                "print('kind', s.kind);\n";
    std::string why;
    CHECK(setScriptSpec(g, n, spec, &why));
    CHECK(isJsScriptNode(*g.node(n)));
    g.setValue(n, "s", {Value::geometry(std::shared_ptr<const ON_Geometry>(srf))});
    g.setValue(n, "p", {Value::point(ON_3dPoint(0, 0, 7))});
    compute();
    const NodeState* st = g.state(n);
    CHECK(st && st->error.empty());
    if (st && !st->error.empty()) std::printf("    js node: %s\n", st->error.c_str());
    if (st && st->outputs.size() == 7) {
        const ON_3dPoint* mid = st->outputs[0].empty() ? nullptr : st->outputs[0][0].asPoint();
        CHECK(mid && std::abs(mid->x - 5) < 1e-9 && std::abs(mid->y - 5) < 1e-9 && std::abs(mid->z - 1.25) < 1e-9);
        const ON_3dVector* up = st->outputs[1].empty() ? nullptr : st->outputs[1][0].asVector();
        CHECK(up && up->z > 0.9);
        CHECK(!st->outputs[2].empty() && std::abs(*st->outputs[2][0].asNumber() - 7) < 1e-6);
        const Value::Geometry* iso = st->outputs[3].empty() ? nullptr : st->outputs[3][0].asGeometry();
        CHECK(iso && ON_Curve::Cast(iso->get()));
        CHECK(!st->outputs[4].empty() && std::abs(*st->outputs[4][0].asNumber() - std::sqrt(100 + 2.5 * 2.5)) < 1e-3);  // dn.curveLength rounds
        CHECK(st->outputs[5].size() == 3);
        CHECK(!st->outputs[6].empty() && toText(st->outputs[6][0]).find("kind") != std::string::npos);
    } else CHECK(false);
    // A JavaScript error is the node's error, with its line; Python is not involved (no python3 needed).
    spec.code = "mid = [0, 0, 0];\nthrow new Error('no wall here');\n";
    CHECK(setScriptSpec(g, n, spec));
    compute();
    CHECK(g.state(n)->error.find("line 2") != std::string::npos && g.state(n)->error.find("no wall here") != std::string::npos);
    // The sandbox holds: no file or network access from a node either.
    spec.code = "mid = [typeof require, typeof XMLHttpRequest].join(',');\n";
    spec.outputs = {{"mid", Type::Text, false}};
    CHECK(setScriptSpec(g, n, spec));
    compute();
    CHECK(!g.state(n)->outputs.empty() && !g.state(n)->outputs[0].empty() && toText(g.state(n)->outputs[0][0]) == "undefined,undefined");
    // A JavaScript word as a port name is refused.
    spec.inputs = {{"var", Type::Any, false}};
    CHECK(!setScriptSpec(g, n, spec, &why) && why.find("JavaScript") != std::string::npos);
}

// ---- Card 39D (docs/commands/batch39_plan.md): the Python script node's dn.

namespace {

bool havePython() { return !dn::nodes::pythonExecutable().empty(); }

// A curved surface 30 x 20 (degree 3, 4 x 4 control points) to read.
std::shared_ptr<const ON_Geometry> wavySurface()
{
    ON_NurbsSurface* s = ON_NurbsSurface::New(3, false, 4, 4, 4, 4);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) s->SetCV(i, j, ON_3dPoint(10.0 * i, 20.0 * j / 3.0, std::sin(i * 1.3 + j * 0.7) * 4.0 + (i == 2 ? 3 : 0)));
    return std::shared_ptr<const ON_Geometry>(s);
}

// One script node (Python or JavaScript) with these ports and code, computed once; its state.
struct OneScript {
    dn::nodes::Graph g;
    dn::nodes::NodeId n = 0;
    dn::Document model;
    OneScript(bool js, const std::vector<dn::nodes::ScriptPort>& ins, const std::vector<dn::nodes::ScriptPort>& outs, const std::string& code,
              const std::vector<std::pair<std::string, dn::nodes::Data>>& values)
    {
        using namespace dn::nodes;
        n = g.add(js ? kJsScriptKind : kScriptKind, 0, 0);
        ScriptSpec spec = scriptSpecOf(*g.node(n));
        spec.inputs = ins;
        spec.outputs = outs;
        spec.code = code;
        std::string why;
        CHECK(setScriptSpec(g, n, spec, &why));
        if (!why.empty()) std::printf("    spec: %s\n", why.c_str());
        for (const auto& [name, d] : values) g.setValue(n, name, d);
        EvalContext ctx;
        ctx.model = &model;
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    const dn::nodes::NodeState& st() const { return *g.state(n); }
    const dn::nodes::Data& out(size_t i) const
    {
        static const dn::nodes::Data none;
        return i < st().outputs.size() ? st().outputs[i] : none;
    }
};

bool samePoints(const dn::nodes::Data& a, const dn::nodes::Data& b, bool vectors)
{
    if (a.size() != b.size() || a.empty()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const ON_3dPoint p = vectors ? ON_3dPoint(*a[i].asVector()) : *a[i].asPoint();
        const ON_3dPoint q = vectors ? ON_3dPoint(*b[i].asVector()) : *b[i].asPoint();
        if (!(p == q)) return false;  // to the last bit
    }
    return true;
}

// The script's own python3 processes still running (none should be after a run).
int leftOver(const std::string& pidFile)
{
    std::ifstream f(pidFile);
    int alive = 0;
    long pid = 0;
    while (f >> pid)
        if (pid > 0 && kill(pid_t(pid), 0) == 0) ++alive;
    return alive;
}

}  // namespace

// Acceptance 1: dn.surface_at in Python gives the JavaScript node's values to the last bit (a 10 x 10 grid of points and
// normals), one call at a time and as one list; the other functions agree too.
TEST(code_python_dn_same_as_js)
{
    using namespace dn::nodes;
    if (!havePython()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    const auto srf = wavySurface();
    const std::vector<ScriptPort> ins = {{"s", Type::Geometry, false}};
    const std::vector<ScriptPort> outs = {{"P", Type::Point, false}, {"N", Type::Vector, false}, {"Q", Type::Point, false}, {"L", Type::Number, false},
                                          {"C", Type::Point, false}};
    const std::vector<std::pair<std::string, Data>> vals = {{"s", {Value::geometry(srf)}}};
    const OneScript js(true, ins, outs,
                       "P = []; N = []; Q = []; L = []; C = [];\n"
                       "for (let i = 0; i < 10; i++) for (let j = 0; j < 10; j++) {\n"
                       "  const e = dn.surfaceAt(s, i / 9, j / 9, {normalized: true}); P.push(e.point); N.push(e.normal);\n"
                       "  Q.push(dn.closestPoint(s, [i * 3.1, j * 2.2, 9]).point);\n"
                       "}\n"
                       "const iso = dn.isocurve(s, 'v', 0.3, {normalized: true});\n"
                       "L = [dn.curveLength(iso), dn.lengthAt(iso, 0.5), dn.curveDomain(iso)[1], dn.surfaceDomain(s).u[1]];\n"
                       "C = [0, 3, 7.5].map(function (l) { return dn.pointAtLength(iso, l).point; }).concat([dn.curveAt(iso, 0.25, {normalized: true}).point]);\n",
                       vals);
    CHECK(js.st().error.empty());
    if (!js.st().error.empty()) std::printf("    js: %s\n", js.st().error.c_str());
    const OneScript py(false, ins, outs,
                       "P, N, Q = [], [], []\n"
                       "for i in range(10):\n"
                       "    for j in range(10):\n"
                       "        e = dn.surface_at(s, i / 9, j / 9, normalized=True)\n"
                       "        P.append(e.point); N.append(e.normal)\n"
                       "        Q.append(dn.closest_point(s, (i * 3.1, j * 2.2, 9)).point)\n"
                       "iso = dn.isocurve(s, 'v', 0.3, normalized=True)\n"
                       "L = [dn.curve_length(iso), dn.length_at(iso, 0.5), dn.curve_domain(iso)[1], dn.surface_domain(s).u[1]]\n"
                       "C = [r.point for r in dn.point_at_length(iso, [0, 3, 7.5])] + [dn.curve_at(iso, 0.25, normalized=True).point]\n",
                       vals);
    CHECK(py.st().error.empty());
    if (!py.st().error.empty()) std::printf("    python: %s\n", py.st().error.c_str());
    CHECK(py.out(0).size() == 100);
    CHECK(samePoints(py.out(0), js.out(0), false));
    CHECK(samePoints(py.out(1), js.out(1), true));
    CHECK(samePoints(py.out(2), js.out(2), false));
    CHECK(samePoints(py.out(4), js.out(4), false));
    CHECK(py.out(3).size() == 4 && js.out(3).size() == 4);
    for (size_t i = 0; i < 4 && i < py.out(3).size() && i < js.out(3).size(); ++i) {
        const double a = *py.out(3)[i].asNumber(), b = *js.out(3)[i].asNumber();
        std::printf("    L[%zu]: python %.17g, javascript %.17g\n", i, a, b);
        // JavaScript's dn.curveLength reads the object's details (rounded to 4 decimals for showing); the rest to the last bit.
        CHECK(i == 0 ? std::abs(a - b) <= 0.5e-4 + 1e-12 : a == b);
    }
    // The whole grid as one list: the same values again.
    const OneScript batch(false, ins, outs,
                          "E = dn.surface_at(s, [(i / 9, j / 9) for i in range(10) for j in range(10)], normalized=True)\n"
                          "P = [e.point for e in E]\nN = [e.normal for e in E]\n"
                          "Q = [r.point for r in dn.closest_point(s, [(i * 3.1, j * 2.2, 9) for i in range(10) for j in range(10)])]\n",
                          vals);
    CHECK(batch.st().error.empty());
    CHECK(samePoints(batch.out(0), js.out(0), false));
    CHECK(samePoints(batch.out(1), js.out(1), true));
    CHECK(samePoints(batch.out(2), js.out(2), false));
    // An isocurve made in Python is geometry the node gives out.
    const OneScript iso(false, ins, {{"G", Type::Geometry, false}, {"K", Type::Text, false}},
                        "G = dn.isocurve(s, 'u', [0.2, 0.8], normalized=True)\nK = G[0].kind\n", vals);
    CHECK(iso.st().error.empty() && iso.out(0).size() == 2 && iso.out(0)[0].asGeometry() && ON_Curve::Cast(iso.out(0)[0].asGeometry()->get()));
    CHECK(!iso.out(1).empty() && toText(iso.out(1)[0]) == "Curve");
}

// Acceptance 2: 10000 closest points on a surface, one call each and as one list (times printed for the card).
TEST(code_python_dn_batch_closest_point)
{
    using namespace dn::nodes;
    if (!havePython()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    const auto srf = wavySurface();
    const std::vector<std::pair<std::string, Data>> vals = {{"s", {Value::geometry(srf)}}};
    const std::string pts = "pts = [(0.3 * (k % 100), 0.2 * (k // 100), 6.0) for k in range(10000)]\n";
    QElapsedTimer t;
    t.start();
    const OneScript one(false, {{"s", Type::Geometry, false}}, {{"D", Type::Number, false}},
                        pts + "D = sum(dn.closest_point(s, p).distance for p in pts)\n", vals);
    const qint64 msOne = t.restart();
    const OneScript all(false, {{"s", Type::Geometry, false}}, {{"D", Type::Number, false}},
                        pts + "D = sum(r.distance for r in dn.closest_point(s, pts))\n", vals);
    const qint64 msAll = t.elapsed();
    CHECK(one.st().error.empty() && all.st().error.empty());
    if (!one.st().error.empty()) std::printf("    one by one: %s\n", one.st().error.c_str());
    CHECK(!one.out(0).empty() && !all.out(0).empty() && *one.out(0)[0].asNumber() == *all.out(0)[0].asNumber());
    std::printf("    10000 closest points: one call each %lld ms, one list %lld ms\n", (long long)msOne, (long long)msAll);
    CHECK(msAll < testing::loadScaled(10) * 1000);  // card 56A
}

// Acceptance 4: a wrong argument, geometry of the wrong kind, an exception of the code's own: the error names the user's
// line; a script that runs on (calling dn or not) is stopped at its time limit; no python3 (nor what it started) is left.
TEST(code_python_dn_errors_and_no_leftovers)
{
    using namespace dn::nodes;
    if (!havePython()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    const auto srf = wavySurface();
    ON_LineCurve* line = new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    const std::vector<ScriptPort> ins = {{"s", Type::Geometry, false}, {"c", Type::Geometry, false}};
    const std::vector<std::pair<std::string, Data>> vals = {{"s", {Value::geometry(srf)}}, {"c", {Value::geometry(std::shared_ptr<const ON_Geometry>(line))}}};
    auto errorOf = [&](const std::string& code) {
        const OneScript o(false, ins, {{"a", Type::Any, false}}, code, vals);
        std::printf("    %s\n", o.st().error.c_str());
        return o.st().error;
    };
    std::string e = errorOf("a = 1\n\na = dn.surface_at(s, 'half', 0.5)\n");
    CHECK(e.find("line 3:") == 0 && e.find("surface_at: u is a number") != std::string::npos);
    e = errorOf("x = 2\na = dn.surface_at(c, 0.5, 0.5)\n");
    CHECK(e.find("line 2:") == 0 && e.find("surface_at: the Curve given is not a surface") != std::string::npos);
    e = errorOf("a = dn.point_at_length(s, 5)\n");
    CHECK(e.find("line 1:") == 0 && e.find("point_at_length: the Surface given is not a curve") != std::string::npos);
    e = errorOf("def f(k):\n    if k > 2:\n        raise RuntimeError('no wall here')\n    return k\na = [f(k) for k in range(5)]\n");
    CHECK(e.find("line 3:") == 0 && e.find("RuntimeError: no wall here") != std::string::npos);
    e = errorOf("a = dn.closest_point(s, [(0, 0, 0), 'x'])\n");
    CHECK(e.find("line 1:") == 0 && e.find("closest_point: the point is (x, y, z)") != std::string::npos);
    e = errorOf("a = dn.surface_at([s], 0.5, 0.5)\n");
    CHECK(e.find("line 1:") == 0 && e.find("a list of one") != std::string::npos);

    // Endless: one in plain Python (it also starts a child process), one calling dn on and on. Each writes its pids.
    const char* tmp = std::getenv("TMPDIR");
    const std::string pidFile = std::string(tmp && *tmp ? tmp : "/tmp") + "/dnurbs-39d-pids-" + std::to_string(getpid());
    std::remove(pidFile.c_str());
    const std::vector<std::pair<ScriptPort, Data>> in = {{{"s", Type::Geometry, false}, {Value::geometry(srf)}}};
    QElapsedTimer t;
    t.start();
    ScriptResult r = runPython("import os, subprocess\nchild = subprocess.Popen(['sleep', '60'])\n"
                               "open(" + std::string("'") + pidFile + "', 'a').write('%d %d\\n' % (os.getpid(), child.pid))\n"
                               "while True:\n    pass\n",
                               in, {{"a", Type::Any, false}}, {}, 2);
    std::printf("    endless: %s (%lld ms)\n", r.error.c_str(), (long long)t.elapsed());
    CHECK(!r.ok && r.error.find("longer than 2 seconds") != std::string::npos && t.elapsed() < testing::loadScaled(6) * 1000);
    t.restart();
    r = runPython("import os\nopen('" + pidFile + "', 'a').write('%d\\n' % os.getpid())\nk = 0\n"
                  "while True:\n    k += dn.surface_at(s, 0.5, 0.5, normalized=True).point.z\n",
                  in, {{"a", Type::Any, false}}, {}, 2);
    std::printf("    endless dn: %s (%lld ms)\n", r.error.c_str(), (long long)t.elapsed());
    CHECK(!r.ok && r.error.find("longer than 2 seconds") != std::string::npos && t.elapsed() < testing::loadScaled(6) * 1000);
    // Stopped by the window (progress says no).
    t.restart();
    r = runPython("import os\nopen('" + pidFile + "', 'a').write('%d\\n' % os.getpid())\nwhile True:\n    dn.surface_domain(s)\n",
                  in, {{"a", Type::Any, false}}, [&](const std::string&, double) { return t.elapsed() < 500; }, 20);
    CHECK(!r.ok && r.error == "Stopped." && t.elapsed() < testing::loadScaled(4) * 1000);
    // An error inside dn's answer: the run goes on to the next script normally.
    r = runPython("a = dn.surface_at(s, 0.5, 0.5).point.z\n", in, {{"a", Type::Number, false}}, {}, 20);
    CHECK(r.ok);
    usleep(200000);
    CHECK(leftOver(pidFile) == 0);
    std::ifstream f(pidFile);
    int count = 0;
    long pid = 0;
    while (f >> pid) ++count;
    CHECK(count == 4);  // the three pythons and the child
    std::remove(pidFile.c_str());
}

// Acceptance 3: the brick wall script graph with the wall read in Python (brick_wall_python_dn.dnnodes, made from
// brick_wall_script.dnnodes) lays the same bricks as the one sampling it with nodes first. The files are the user's
// (testfiles/, not in the repository): skipped when they are not there.
TEST(code_python_dn_brick_wall)
{
    using namespace dn::nodes;
    const std::string dir = std::string(DNURBS_SOURCE_DIR) + "/testfiles/gh_rebuild/brick/";
    std::ifstream probe(dir + "brick_wall_python_dn.dnnodes");
    if (!havePython() || !probe) {
        std::printf("    (no python3 or no %s: skipped)\n", dir.c_str());
        return;
    }
    dn::Document model;
    std::string why;
    CHECK(dn::read3dm(model, dir + "brick_wall.3dm", &why));
    struct Laid {
        std::string info;
        std::vector<ON_3dPoint> centres;
        qint64 ms = 0;
    };
    auto lay = [&](const std::string& file) {
        Laid r;
        std::ifstream f(dir + file);
        std::stringstream text;
        text << f.rdbuf();
        Graph g;
        CHECK(readGraph(text.str(), g, &why));
        clearScriptCache();
        EvalContext ctx;
        ctx.model = &model;
        QElapsedTimer t;
        t.start();
        Evaluator ev(g);
        ev.runAll(ctx);
        r.ms = t.elapsed();
        for (const Node& n : g.nodes()) {
            if (n.prop("name") != "Courses") continue;
            const NodeState* st = g.state(n.id);
            CHECK(st && st->error.empty());
            if (!st) continue;
            if (!st->error.empty()) std::printf("    %s: %s\n", file.c_str(), st->error.c_str());
            const NodeKind* k = findKind(n.kind);
            for (size_t o = 0; k && o < k->outputs.size() && o < st->outputs.size(); ++o) {
                if (k->outputs[o].name == "Info" && !st->outputs[o].empty()) r.info = toText(st->outputs[o][0]);
                if (k->outputs[o].name == "C")
                    for (const Value& v : st->outputs[o])
                        if (const ON_3dPoint* p = v.asPoint()) r.centres.push_back(*p);
            }
        }
        std::printf("    %s: %s, %zu bricks, %lld ms\n", file.c_str(), r.info.c_str(), r.centres.size(), (long long)r.ms);
        return r;
    };
    const Laid nodesFirst = lay("brick_wall_script.dnnodes");
    const Laid direct = lay("brick_wall_python_dn.dnnodes");
    CHECK(direct.centres.size() == 1129 && direct.info.find("total 1129") != std::string::npos);
    CHECK(direct.info == nodesFirst.info);
    size_t close = 0;
    double worst = 0;
    for (const ON_3dPoint& p : direct.centres) {
        double best = 1e300;
        for (const ON_3dPoint& q : nodesFirst.centres) best = std::min(best, p.DistanceTo(q));
        if (best < 5) ++close;
        worst = std::max(worst, best);
    }
    std::printf("    %zu of %zu bricks within 5 mm of the nodes-first graph's (farthest %.3g mm)\n", close, direct.centres.size(), worst);
    CHECK(close == direct.centres.size());
}

int main(int argc, char** argv)
{
    // Card THREE-JS2: a window system for dn.three.font (Qt reads the system's fonts through it); none is shown.
#ifdef Q_OS_WIN
    // Windows' own platform (no window is shown): Qt's offscreen one cannot read Windows' fonts.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "windows");
#else
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int n = 0;
    for (auto& [name, fn] : testing::tests()) {
        if (argc > 1 && name.find(argv[1]) == std::string::npos) continue;  // one test by a part of its name
        std::printf("---- %s\n", name.c_str());
        const int before = testing::failed;
        fn();
        ++n;
        std::printf("%s %s\n", testing::failed == before ? "ok  " : "FAIL", name.c_str());
    }
    std::printf("%d tests, %d checks, %d failed\n", n, testing::checks, testing::failed);
    return testing::failed ? 1 : 0;
}

// Card 47C (docs/commands/tracery.md section 14): dn.tracery's motifs: listed, expanded without adding, a design added,
// a root changed (its bars made again in place at the end of the run), deleted with its bars.
TEST(code_tracery_motifs_47c)
{
    Session s;
    auto r = s.code(QStringLiteral("const m = dn.tracery.motifs();\nreturn [m.motifs.length, m.examples.length, m.defaults.count];"));
    CHECK(r.ok && r.returned.toArray().at(0).toInt() == 7 && r.returned.toArray().at(1).toInt() >= 7);
    if (!r.ok) show(r);
    r = s.code(QStringLiteral("const x = dn.tracery.motif({motif: 'foils', count: 5, cusps: true});\nreturn [x.ok, x.bars.openings];"));
    CHECK(r.ok && r.returned.toArray().at(0).toBool() && r.returned.toArray().at(1).toInt() == 6);
    CHECK(s.doc.objects().empty());  // expanded, not added
    r = s.code(QStringLiteral("const d = dn.tracery.design({example: 'window', at: [10, 0, 0]}, 'W');\nreturn [d.name, d.bars, d.made.length];"));
    CHECK(r.ok && r.returned.toArray().at(0).toString() == QStringLiteral("W") && r.returned.toArray().at(2).toInt() > 10);
    if (!r.ok) show(r);
    const qint64 bars = r.ok ? r.returned.toArray().at(1).toInteger() : 0;
    const dn::Object* b = s.doc.find(dn::ObjectId(bars));
    CHECK(b && ON_Brep::Cast(b->geometry.get()));
    const ON_BoundingBox before = b ? b->geometry->BoundingBox() : ON_BoundingBox();
    r = s.code(QStringLiteral("dn.tracery.root('W', 'S', 140);\nconst g = dn.tracery.get('W');\nreturn [g.bars, g.spec.size];"));
    CHECK(r.ok && r.returned.toArray().at(0).toInteger() == bars && r.returned.toArray().at(1).toDouble() == 140);
    b = s.doc.find(dn::ObjectId(bars));
    CHECK(b && b->geometry->BoundingBox().Diagonal().Length() > before.Diagonal().Length() * 1.15);  // the bars followed (wider, the jambs as they were)
    r = s.code(QStringLiteral("dn.tracery.delete('W');\nreturn dn.tracery.list().length;"));
    CHECK(r.ok && r.returned.toInt() == 0);
    CHECK(!s.doc.find(dn::ObjectId(bars)));
}

// Card 58H (batch46 line 214): a long answer comes back cut but still valid JSON of its kind, with a note.
TEST(code_long_answer_stays_json_58h)
{
    Session s;
    auto r = s.code(QStringLiteral("const a = []; for (let i = 0; i < 5000; i++) a.push({i: i, name: 'point ' + i}); return a;"));
    CHECK(r.ok && r.returned.isArray());
    const QJsonArray a = r.returned.toArray();
    CHECK(a.size() > 100 && a.size() < 5000 && a.at(0).toObject().value(QStringLiteral("i")).toInt() == 0);
    CHECK(json(r.returned).size() <= 20002);
    CHECK(has(r.notes.join(QStringLiteral("|")), "5000 entries") && has(r.notes.join(QStringLiteral("|")), "slice("));

    r = s.code(QStringLiteral("const o = {small: 1}; for (let i = 0; i < 40; i++) o['k' + i] = 'x'.repeat(1000); return o;"));
    CHECK(r.ok && r.returned.isObject() && r.returned.toObject().contains(QStringLiteral("k0")));
    CHECK(has(r.notes.join(QStringLiteral("|")), "were left out"));
}

// Card 58H (batch46 line 214): undoing dn.tracery.delete brings the design's bars back with its graph and curves.
TEST(code_tracery_delete_undo_58h)
{
    Session s;
    auto r = s.code(QStringLiteral("const d = dn.tracery.design({example: 'window', at: [0, 0, 0]}, 'W');\nreturn d.bars;"));
    CHECK(r.ok);
    const size_t all = s.doc.objects().size();
    const dn::ObjectId bars = dn::ObjectId(r.returned.toInteger());
    CHECK(s.doc.find(bars));
    r = s.code(QStringLiteral("dn.tracery.delete('W');\nreturn dn.tracery.list().length;"));
    CHECK(r.ok && !s.doc.find(bars));
    CHECK(s.doc.undo());
    std::printf("    after undo: %zu of %zu objects, bars %s\n", s.doc.objects().size(), all, s.doc.find(bars) ? "back" : "missing");
    CHECK(s.doc.objects().size() == all);
    CHECK(s.doc.find(bars) != nullptr);
}

// Card 77H (batch58 58J): points dn gives back pass straight into other dn functions; dn.random repeats for a seed;
// dn.divide / dn.divideLength; family beside kind; the overview says a script cannot ask mid-run.
TEST(code_script_api_77h)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const srf = dn.surface([[[0, 0, 0], [0, 10, 0]], [[10, 0, 0], [10, 10, 4]]], {degreeU: 1, degreeV: 1});\n"
        "const e = dn.surfaceAt(srf, 0.5, 0.5, {normalized: true});\n"
        "const c = dn.circle(e.point, 2, {normal: e.normal});\n"
        "const q = dn.closestPoint(srf, [3, 4, 9]);\n"
        "const l = dn.line([0, 0, 0], [30, 0, 0]);\n"
        "const k = dn.curveAt(l, 0.5, {normalized: true});\n"
        "dn.points([q.point, k.point]);\n"
        "return [Array.isArray(e.point), Array.isArray(q.point), Array.isArray(k.tangent), c.id > 0];"));
    if (!r.ok) std::printf("    %s\n", qPrintable(r.error));
    CHECK(r.ok && r.returned.toArray() == QJsonArray({true, true, true, true}));

    r = s.code(QStringLiteral(
        "const a = dn.random(7), b = dn.random(7), c = dn.random(8);\n"
        "const x = [a(), a.range(2, 3), a.int(1, 6)], y = [b(), b.range(2, 3), b.int(1, 6)], z = c();\n"
        "return [x[0] === y[0] && x[1] === y[1] && x[2] === y[2], x[0] !== z, x[0] >= 0 && x[0] < 1, x[2] >= 1 && x[2] <= 6, dn.random(3).shuffle([1, 2, 3, 4]).length];"));
    CHECK(r.ok && r.returned.toArray() == QJsonArray({true, true, true, true, 4}));

    r = s.code(QStringLiteral(
        "const l = dn.line([0, 0, 0], [100, 0, 0]);\n"
        "const d = dn.divide(l, 4), dl = dn.divideLength(l, 30);\n"
        "const ring = dn.circle([0, 0, 0], 10);\n"
        "return [d.length, d[1].point[0], dl.length, dl[3].point[0], dl[3].length, dn.divide(ring, 6).length, Array.isArray(d[2].point)];"));
    if (!r.ok) std::printf("    %s\n", qPrintable(r.error));
    const QJsonArray dv = r.returned.toArray();
    CHECK(r.ok && dv.size() == 7 && dv[0].toInt() == 5 && std::abs(dv[1].toDouble() - 25) < 1e-6 && dv[2].toInt() == 4 &&
          std::abs(dv[3].toDouble() - 90) < 1e-6 && std::abs(dv[4].toDouble() - 90) < 1e-6 && dv[5].toInt() == 6 && dv[6].toBool());

    r = s.code(QStringLiteral(
        "const b = dn.box([0, 0, 0], [10, 10, 10]), l = dn.line([0, 0, 0], [5, 0, 0]);\n"
        "const s = dn.planarSurface(dn.rectangle([20, 0, 0], 5, 5));\n"
        "return [dn.get(b).family, dn.get(l).family, dn.get(s).family, dn.objects({kind: 'curve'}).length >= 1];"));
    if (!r.ok) std::printf("    %s\n", qPrintable(r.error));
    std::printf("    families: %s\n", QJsonDocument(r.returned.toArray()).toJson(QJsonDocument::Compact).constData());
    CHECK(r.ok && r.returned.toArray().at(0).toString() == u"polysurface" && r.returned.toArray().at(1).toString() == u"curve" &&
          r.returned.toArray().at(2).toString() == u"surface" && r.returned.toArray().at(3).toBool());

    const QString overview = dn::code::describeScriptApi(QString(), QString());
    CHECK(overview.contains(QStringLiteral("cannot stop to ask")) && overview.contains(QStringLiteral("dn.random(seed)")));
    CHECK(dn::code::describeScriptApi(QStringLiteral("divideLength"), QString()).contains(QStringLiteral("dn.divide(curve, count)")));
}

// 2026-12-27: a row of a run's answer is made without measuring the whole shape (0.6 s a balloon): what it shows is
// what get_object shows, and get_object still measures.
TEST(code_rows_leave_the_long_measuring_out)
{
    Session s;
    const auto r = s.code(QStringLiteral("dn.command('SubDSphere 0,0,0 10'); dn.box([20, 0, 0], [30, 10, 10]); return 1;"));
    if (!r.ok) std::printf("    %s\n", qPrintable(r.error));
    CHECK(r.ok && r.made.size() == 2);
    for (const QJsonValue& v : r.made) {
        const QJsonObject row = v.toObject();
        const dn::Object* o = s.doc.find(dn::ObjectId(row.value(u"id").toInteger()));
        CHECK(o != nullptr);
        if (!o) continue;
        const dn::Info whole = dn::objectDetails(s.doc, *o), brief = dn::objectDetails(s.doc, *o, false);
        const QJsonObject w = QJsonDocument::fromJson(QByteArray::fromStdString(whole.json())).object();
        const QJsonObject b = QJsonDocument::fromJson(QByteArray::fromStdString(brief.json())).object();
        for (const char* k : {"kind", "layer", "closed", "volume", "area", "faces", "edges", "vertices"}) {
            if (w.contains(QLatin1String(k))) CHECK(row.value(QLatin1String(k)) == w.value(QLatin1String(k)));
        }
        CHECK(row.contains(u"volume") && row.contains(u"faces"));
        CHECK(w.contains(u"openings") && !b.contains(u"openings"));
        if (ON_SubD::Cast(o->geometry.get())) CHECK(w.contains(u"nurbs_continuity") && !b.contains(u"nurbs_continuity"));
    }
}
