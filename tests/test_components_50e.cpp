// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50E (docs/commands/batch50_components.md "50E"): the example that closes batch 50. One window type placed on
// three hosts side by side (the south wall of a box, a curved facade, a pitched roof as skylights); its frame width
// changed, then the curved host's shape changed, and all three follow.
//
// Two ways, both tested in millimetres and in metres:
//   - the node example arch_components_50e (data/node_examples/index.json): built as the editor opens it (its lengths
//     written in metres, converted to the model's units), computed, its two sliders moved;
//   - the same with commands, as its notes tell: ComponentType Duplicate, PlaceComponent on three hosts (Mode=Plan on
//     the roof), ComponentType Edit=... FrameWidth=, and ScaleNU on the curve the curved host was extruded from with
//     History on.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/ArcMath.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/Meshing.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

namespace {

namespace pl = dn::place;
namespace pd = dn::place::detail;
namespace nd = dn::nodes;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }

std::string readText(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// Every vertex of a brep (or a geometry's box), hashed: tells a changed shape from an unchanged one.
std::uint64_t shapeHash(const ON_Geometry* g)
{
    std::uint64_t h = 1469598103934665603ull;
    auto add = [&](double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.9g", v);
        for (const char* c = b; *c; ++c) h = (h ^ (unsigned char)*c) * 1099511628211ull;
    };
    if (const ON_Brep* b = ON_Brep::Cast(g)) {
        add(b->m_V.Count()), add(b->m_F.Count());
        for (int i = 0; i < b->m_V.Count(); ++i) add(b->m_V[i].point.x), add(b->m_V[i].point.y), add(b->m_V[i].point.z);
    } else if (g) {
        const ON_BoundingBox bb = g->BoundingBox();
        add(bb.m_min.x), add(bb.m_min.y), add(bb.m_min.z), add(bb.m_max.x), add(bb.m_max.y), add(bb.m_max.z);
    }
    return h;
}
double volume(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? std::abs(dn::meshVolume(*b)) : 0;
}

// ---------------------------------------------------------------------------------------------- the node example

const char* kKey = "arch_components_50e";

// The example's graph as the editor opens it: the index entry built, its metre lengths in the model's units.
bool buildExample(nd::Graph& g, double perMetre)
{
    std::string why;
    const auto index = dn::json::parse(readText(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/index.json"), &why);
    if (!index || !index->get("examples")) return false;
    for (const auto& e : index->get("examples")->items)
        if (e.str("key") == kKey) {
            const nd::BuildResult b = nd::buildGraph(g, *e.get("graph"));
            if (!b.ok) std::printf("    %s\n", b.error.c_str());
            if (!b.ok) return false;
            nd::convertMetreValues(g, perMetre);
            return true;
        }
    return false;
}

struct PlaceOut {
    std::vector<std::uint64_t> parts;  // each component's shape
    std::vector<double> volumes;       // each component's volume (frame and pane)
    std::vector<std::string> where;    // each one's placement ("S=… Z=… Piece=… Width=… Height=…")
    std::uint64_t host = 0;
    ON_BoundingBox hostBox;
    long refused = -1;
    long faces = 0;
};
PlaceOut placeOut(const nd::Graph& g, const char* name)
{
    PlaceOut o;
    const nd::NodeState* s = g.state(nd::findNamedNode(g, name));
    if (!s) return o;
    if (!s->error.empty()) std::printf("    %s: %s\n", name, s->error.c_str());
    for (const auto& w : s->warnings) std::printf("    %s: %s\n", name, w.c_str());
    if (!s->outputs[0].empty()) {
        const ON_Geometry* h = s->outputs[0][0].asGeometry()->get();
        o.host = shapeHash(h), o.hostBox = h->BoundingBox();
        if (const ON_Brep* b = ON_Brep::Cast(h)) o.faces += b->m_F.Count();
    }
    for (const auto& v : s->outputs[1]) {
        const ON_Geometry* c = v.asGeometry()->get();
        o.parts.push_back(shapeHash(c)), o.volumes.push_back(volume(c));
        if (const ON_Brep* b = ON_Brep::Cast(c)) o.faces += b->m_F.Count();
    }
    for (const auto& v : s->outputs[2]) o.where.push_back(v.asText() ? *v.asText() : std::string());
    if (!s->outputs[3].empty() && s->outputs[3][0].asInteger()) o.refused = long(*s->outputs[3][0].asInteger());
    return o;
}

void nodeExampleIn(ON::LengthUnitSystem units)
{
    const double m = ON::UnitScale(ON::LengthUnitSystem::Meters, units);  // model units per metre
    const char* unitName = units == ON::LengthUnitSystem::Meters ? "m" : "mm";
    nd::Graph g;
    CHECK(buildExample(g, m));
    dn::Document model;
    model.setUnits(units);
    nd::EvalContext ctx;
    ctx.model = &model;
    auto run = [&] {
        nd::Evaluator ev(g);
        ev.runAll(ctx);
    };
    run();
    for (const nd::Node& n : g.nodes()) {
        const nd::NodeState* s = g.state(n.id);
        CHECK(s && s->error.empty() && s->warnings.empty());
    }
    const char* hosts[3] = {"on_box", "on_curve", "on_roof"};
    PlaceOut a[3];
    long faces = 0, parts = 0;
    for (int i = 0; i < 3; ++i) {
        a[i] = placeOut(g, hosts[i]);
        CHECK(a[i].parts.size() == 3 && a[i].refused == 0 && a[i].where.size() == 3);
        if (std::getenv("DN50E_VERBOSE"))
            for (const auto& w : a[i].where) std::printf("    %s: %s\n", hosts[i], w.c_str());
        faces += a[i].faces, parts += long(a[i].parts.size());
    }
    std::printf("    %s: 3 hosts, %ld windows, %ld faces in all (hosts with their openings and the windows)\n", unitName, parts, faces);
    CHECK(faces < 2000);
    // The curved facade: S along its section from the south-west corner, as the example sets it (3.9, 7.85, 11.8 m), Z 1.2 m.
    if (a[1].where.size() == 3) {
        CHECK(has(a[1].where[0], "Z=" + std::string(units == ON::LengthUnitSystem::Meters ? "1.2" : "1200")));
        CHECK(has(a[1].where[1], units == ON::LengthUnitSystem::Meters ? "S=7.85" : "S=7850"));
    }
    // The skylights lie in the south slope (2.5 m up over 3.5 m): each one's box is taller than its plan depth would be
    // flat, and above the eaves.
    if (!a[2].parts.empty()) {
        const nd::NodeState* s = g.state(nd::findNamedNode(g, "on_roof"));
        const ON_BoundingBox sb = s->outputs[1][0].asGeometry()->get()->BoundingBox();
        CHECK(sb.m_min.z > 2.9 * m && sb.m_max.z < 5.5 * m && sb.m_max.z - sb.m_min.z > 0.8 * m);
    }

    // 1. The type's frame width, 60 -> 150 mm: all nine windows change (more frame), none moves, the hosts stay.
    const nd::NodeId fw = nd::findNamedNode(g, "frame_width");
    CHECK(fw && g.setValue(fw, "Value", nd::Data{nd::Value::number(0.15 * m)}));
    run();
    PlaceOut b[3];
    for (int i = 0; i < 3; ++i) {
        b[i] = placeOut(g, hosts[i]);
        CHECK(b[i].parts.size() == 3 && b[i].refused == 0);
        CHECK(b[i].where == a[i].where && b[i].host == a[i].host);
        for (size_t j = 0; j < std::min(a[i].parts.size(), b[i].parts.size()); ++j)
            CHECK(b[i].parts[j] != a[i].parts[j] && b[i].volumes[j] > a[i].volumes[j] * 1.2);
    }
    // 2. The curved facade's bulge, 1.8 -> 4 m: its host is cut again, its windows stay at the same S and Z (their
    // placements read the same) but stand elsewhere; the box and the roof do not change.
    const nd::NodeId bulge = nd::findNamedNode(g, "bulge");
    CHECK(bulge && g.setValue(bulge, "Value", nd::Data{nd::Value::number(4.0 * m)}));
    run();
    PlaceOut c[3];
    for (int i = 0; i < 3; ++i) {
        c[i] = placeOut(g, hosts[i]);
        CHECK(c[i].parts.size() == 3 && c[i].refused == 0);
        CHECK(c[i].where == b[i].where);
    }
    CHECK(c[0].host == b[0].host && c[0].parts == b[0].parts);
    CHECK(c[2].host == b[2].host && c[2].parts == b[2].parts);
    CHECK(c[1].host != b[1].host);
    // Still on the arc (south of the returns' line, between them), not carried onto another face by a corner that
    // went soft as the arc got deeper.
    if (const nd::NodeState* cs = g.state(nd::findNamedNode(g, "on_curve")))
        for (const auto& v : cs->outputs[1]) {
            const ON_BoundingBox bb = v.asGeometry()->get()->BoundingBox();
            CHECK(bb.Center().y < -0.3 * m && bb.Center().x > 13 * m && bb.Center().x < 25 * m);
        }
    if (const nd::NodeState* fs = g.state(nd::findNamedNode(g, "front")); fs && !fs->outputs[0].empty()) {
        const ON_Curve* arc = ON_Curve::Cast(fs->outputs[0][0].asGeometry()->get());
        CHECK(arc && near(arc->PointAt(arc->Domain().Mid()).y, -4.0 * m, 1e-6 * m));
    }
    for (size_t j = 0; j < std::min(c[1].parts.size(), b[1].parts.size()); ++j) CHECK(c[1].parts[j] != b[1].parts[j]);
}

// ------------------------------------------------------------------------------------------------ with commands

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    explicit Session(ON::LengthUnitSystem u)
    {
        doc.setUnits(u);
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        player.play(dn::commandFileLines("PlaceComponent Type=arch-window Mode=Facade From=Corner Panel=Flat Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN50E_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId lastId() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    dn::ObjectId add(const ON_Geometry& g)
    {
        doc.beginUndo("host");
        const dn::ObjectId id = doc.add(g);
        doc.endUndo();
        return id;
    }
};

pd::Instance inst(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? pd::instanceOf(*o->geometry).value_or(pd::Instance()) : pd::Instance();
}
std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}

void commandsIn(ON::LengthUnitSystem units)
{
    const double m = ON::UnitScale(ON::LengthUnitSystem::Meters, units);
    Session s(units);
    // The box, 9 x 6 x 4.2 m.
    const ON_3dPoint c[8] = {P(0, 0, 0), P(9 * m, 0, 0), P(9 * m, 6 * m, 0), P(0, 6 * m, 0), P(0, 0, 4.2 * m), P(9 * m, 0, 4.2 * m), P(9 * m, 6 * m, 4.2 * m), P(0, 6 * m, 4.2 * m)};
    std::unique_ptr<ON_Brep> boxB(ON_BrepBox(c));
    const dn::ObjectId box = s.add(*boxB);
    // The curved facade: an arc through (13, 0), (19, -1.8), (25, 0) between short returns, closed, extruded with History on.
    s.line("History Record=Yes");
    const ON_Arc arc = dn::arcStartPointEnd(P(13 * m, 0), P(19 * m, -1.8 * m), P(25 * m, 0), 0.001 * m).value_or(ON_Arc());
    ON_PolyCurve outline;
    outline.Append(new ON_ArcCurve(arc));
    for (const auto& [a, b] : std::vector<std::pair<ON_3dPoint, ON_3dPoint>>{{P(25 * m, 0), P(26.5 * m, 0)},
                                                                            {P(26.5 * m, 0), P(26.5 * m, 7 * m)},
                                                                            {P(26.5 * m, 7 * m), P(11.5 * m, 7 * m)},
                                                                            {P(11.5 * m, 7 * m), P(11.5 * m, 0)},
                                                                            {P(11.5 * m, 0), P(13 * m, 0)}})
        outline.Append(new ON_LineCurve(a, b));
    const dn::ObjectId curve = s.add(outline);
    s.doc.setSelection({curve});
    s.line("ExtrudeCrv Solid=Yes " + num(4.2 * m));
    const dn::ObjectId curved = s.lastId();
    CHECK(curved != curve);
    s.doc.clearSelection();
    // The house: a gable section (eaves 3 m, ridge 5.5 m along x at y 3.5) 9 m long.
    dn::SketchModel sm(0.001 * m);
    dn::s1001::addPrism(sm, {P(29.5 * m, 0, 0), P(29.5 * m, 7 * m, 0), P(29.5 * m, 7 * m, 3 * m), P(29.5 * m, 3.5 * m, 5.5 * m), P(29.5 * m, 0, 3 * m)}, ON_3dVector(9 * m, 0, 0));
    std::unique_ptr<ON_Brep> houseB = sm.toBrep();
    CHECK(houseB != nullptr);
    if (!houseB) return;
    const dn::ObjectId house = s.add(*houseB);

    // One type of our own, on all three.
    CHECK(has(s.line("ComponentType Duplicate=arch-window As=window-e Name=Window_E"), "window-e"));
    std::vector<dn::ObjectId> wins[3];
    for (double S : {1.8, 4.5, 7.2}) {
        CHECK(has(s.line("PlaceComponent Type=window-e Host=" + std::to_string(box) + " Mode=Facade S=" + num(S * m) + " Z=" + num(1.2 * m)), "placed on"));
        wins[0].push_back(s.lastId());
    }
    for (double S : {3.9, 7.85, 11.8}) {
        CHECK(has(s.line("PlaceComponent Type=window-e Host=" + std::to_string(curved) + " Mode=Facade S=" + num(S * m) + " Z=" + num(1.2 * m)), "placed on"));
        wins[1].push_back(s.lastId());
    }
    for (double X : {31.7, 34.0, 36.3}) {
        CHECK(has(s.line("PlaceComponent Type=window-e Host=" + std::to_string(house) + " Mode=Plan X=" + num(X * m) + " Y=" + num(1.75 * m)), "placed on"));
        wins[2].push_back(s.lastId());
    }
    s.line("PlaceComponent Mode=Facade Escape");
    std::vector<std::uint64_t> before[3];
    std::vector<double> vol[3];
    std::vector<ON_3dPoint> at[3];
    for (int i = 0; i < 3; ++i)
        for (dn::ObjectId w : wins[i]) {
            CHECK(inst(s.doc, w).state == "cut" && inst(s.doc, w).type == "window-e");
            before[i].push_back(shapeHash(s.doc.find(w)->geometry.get()));
            vol[i].push_back(volume(s.doc.find(w)->geometry.get()));
            at[i].push_back(inst(s.doc, w).frame.origin);
        }

    // 1. The type's frame width: all nine made again in one step, the answer counts them, placements unchanged.
    const std::string said = s.line("ComponentType Edit=window-e FrameWidth=" + num(0.15 * m));
    CHECK(has(said, "9 objects using it made again"));
    if (!has(said, "9 objects using it made again")) std::printf("    %s\n", said.c_str());
    for (int i = 0; i < 3; ++i)
        for (size_t j = 0; j < wins[i].size(); ++j) {
            const dn::ObjectId w = wins[i][j];
            const pd::Instance I = inst(s.doc, w);
            CHECK(I.state == "cut" && I.frame.origin.DistanceTo(at[i][j]) < 1e-6 * m);
            CHECK(shapeHash(s.doc.find(w)->geometry.get()) != before[i][j] && volume(s.doc.find(w)->geometry.get()) > vol[i][j] * 1.2);
            before[i][j] = shapeHash(s.doc.find(w)->geometry.get());
        }
    // 2. The curved host's curve stretched 1.3 times south (from its back): History makes the host again, its windows
    // are placed again at the same S and Z and cut; the box's and the roof's windows do not move.
    s.doc.setSelection({curve});
    s.line("ScaleNU " + num(19 * m) + "," + num(7 * m) + ",0 1,1.3,1");
    s.doc.clearSelection();
    // The curve really stretched (an arc inside a joined curve used to stay as it was under ScaleNU): its lowest
    // point at 7 - 8.8 x 1.3 m.
    {
        const ON_Curve* cc = ON_Curve::Cast(s.doc.find(curve)->geometry.get());
        double lo = 1e300;
        for (int i = 0; cc && i <= 400; ++i) lo = std::min(lo, cc->PointAt(cc->Domain().ParameterAt(i / 400.0)).y);
        CHECK(near(lo, 7 * m - 8.8 * m * 1.3, 0.005 * m));
    }
    // The host made again from the stretched curve: still the eight faces of a clean extrusion (nothing of the old
    // openings left in it), its back still at y = 7 m.
    const ON_Brep* form = ON_Brep::Cast(pl::formOf(*s.doc.find(curved)).get());
    CHECK(form && form->m_F.Count() == 8);
    if (form)
        for (int i = 0; i < form->m_V.Count(); ++i) CHECK(form->m_V[i].point.y < 7 * m + 1e-6 * m);
    const double S[3] = {3.9, 7.85, 11.8};
    for (size_t j = 0; j < wins[1].size(); ++j) {
        const pd::Instance I = inst(s.doc, wins[1][j]);
        CHECK(I.state == "cut" && near(I.at.s, S[j] * m, 1e-6 * m) && near(I.at.z, 1.2 * m, 1e-6 * m) && I.frame.origin.DistanceTo(at[1][j]) > 0.1 * m);
    }
    CHECK(pl::isHost(*s.doc.find(curved)));
    for (int i : {0, 2})
        for (size_t j = 0; j < wins[i].size(); ++j) CHECK(shapeHash(s.doc.find(wins[i][j])->geometry.get()) == before[i][j]);
    // The scene for --bench-orbit (DN50E_SCENE=<file.3dm>, millimetres): the three hosts and nine windows, and their weight.
    if (const char* path = std::getenv("DN50E_SCENE"); path && units == ON::LengthUnitSystem::Millimeters) {
        long faces = 0;
        for (const auto& o : s.doc.objects())
            if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) faces += b->m_F.Count();
        std::string why;
        CHECK(dn::write3dm(s.doc, path, &why));
        std::printf("    scene written to %s (%ld faces)\n", path, faces);
    }
    // One undo takes the stretch back, windows and all.
    s.line("Undo");
    for (size_t j = 0; j < wins[1].size(); ++j) CHECK(inst(s.doc, wins[1][j]).frame.origin.DistanceTo(at[1][j]) < 1e-6 * m);
    s.line("History Record=No");
}

}  // namespace

TEST(components_50e_node_example)
{
    nodeExampleIn(ON::LengthUnitSystem::Millimeters);
    nodeExampleIn(ON::LengthUnitSystem::Meters);
}

TEST(components_50e_commands)
{
    commandsIn(ON::LengthUnitSystem::Millimeters);
    commandsIn(ON::LengthUnitSystem::Meters);
}

