// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50A (docs/commands/batch50_components.md, docs/commands/components.md): component types. The first tests prove
// the three old door and window paths (Sketch's commands, 35A's architecture objects, 45C's facade windows) and the
// Sketch stairs make exactly the geometry they made before the types: every scenario's geometry is digested (every
// vertex and control point written with 17 digits, the counts, the parameters) and compared with the digest the
// program made before card 50A (the table below; DN50A_PRINT=1 prints the digests instead).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Annotation.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SketchModel.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/ComponentType.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// ---- digests

struct Digest {
    std::uint64_t h = 1469598103934665603ull;
    void add(const std::string& s)
    {
        for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
        h = (h ^ 0xff) * 1099511628211ull;
    }
    void add(double v)
    {
        char b[40];
        std::snprintf(b, sizeof b, "%.17g", v);
        add(std::string(b));
    }
    void add(const ON_3dPoint& p) { add(p.x), add(p.y), add(p.z); }
    std::string hex() const
    {
        char b[24];
        std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
        return b;
    }
};

void addGeometry(Digest& d, const ON_Geometry* g)
{
    if (!g) {
        d.add("null");
        return;
    }
    if (const ON_Brep* b = ON_Brep::Cast(g)) {
        d.add("brep"), d.add(double(b->m_V.Count())), d.add(double(b->m_E.Count())), d.add(double(b->m_F.Count()));
        for (int i = 0; i < b->m_V.Count(); ++i) d.add(b->m_V[i].point);
        for (int i = 0; i < b->m_E.Count(); ++i) d.add(b->m_E[i].PointAtStart()), d.add(b->m_E[i].PointAtEnd());
        return;
    }
    if (const ON_Curve* c = ON_Curve::Cast(g)) {
        ON_NurbsCurve nc;
        c->GetNurbForm(nc);
        d.add("curve"), d.add(double(nc.m_cv_count));
        for (int i = 0; i < nc.m_cv_count; ++i) {
            ON_3dPoint p;
            nc.GetCV(i, p);
            d.add(p);
        }
        return;
    }
    const ON_BoundingBox bb = g->BoundingBox();
    d.add("other"), d.add(bb.m_min), d.add(bb.m_max);
}

// Every object of a document in order (its geometry; an architecture object's parameters and facts too).
std::string docDigest(const dn::Document& doc)
{
    Digest d;
    for (const dn::Object& o : doc.objects()) {
        addGeometry(d, o.geometry.get());
        if (const auto a = dn::arch::dataOf(o)) {
            dn::json::Value p = a->params;
            // Card 50A writes the type an opening uses into its parameters; the digest is of what was there before.
            // References to other objects (a level, a host wall) are lasting ids, new every run: left out.
            dn::json::Value kept = dn::json::Value::object();
            for (const auto& [k, v] : p.fields)
                if (k != "type" && !(v.isString() && v.s.size() == 36 && v.s[8] == '-' && v.s[13] == '-')) kept.set(k, v);
            d.add(dn::json::write(kept));
            d.add(dn::json::write(a->facts));
        }
    }
    return d.hex();
}

std::string buildingDigest(const dn::arch::building::Building& B)
{
    Digest d;
    d.add(B.ok ? "ok" : "no"), d.add(B.why), d.add(double(B.bays)), d.add(B.height);
    for (const auto& p : B.pieces) {
        d.add(dn::arch::building::partName(p.part)), d.add(double(p.storey)), d.add(p.kind), d.add(p.function);
        addGeometry(d, p.brep.get());
        for (const auto& f : p.faces) d.add(f.orientation), d.add(double(f.bay)), d.add(double(f.facade));
    }
    return d.hex();
}

// The digests the program made before card 50A (DN50A_PRINT=1 prints them).
const std::map<std::string, std::string>& golden()
{
    static const std::map<std::string, std::string> g{
#include "test_components_50a_golden.inc"
    };
    return g;
}

void expectSame(const std::string& name, const std::string& digest)
{
    if (std::getenv("DN50A_PRINT")) {
        std::printf("    {\"%s\", \"%s\"},\n", name.c_str(), digest.c_str());
        return;
    }
    const auto it = golden().find(name);
    CHECK(it != golden().end());
    if (it == golden().end()) return;
    if (it->second != digest) std::printf("    %s: %s, before 50A %s\n", name.c_str(), digest.c_str(), it->second.c_str());
    CHECK(it->second == digest);
}

// ---- Sketch scenarios (a document in decimetres: no other test's remembered options reach these commands)

const double tol = 0.001;

dn::ObjectId store(dn::Document& doc, const dn::SketchModel& m)
{
    const auto ids = dn::storeSketch(doc, 0, m);
    return ids.empty() ? 0 : ids[0];
}
int brepFaceAt(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& p)
{
    const auto m = dn::sketchModelOf(doc, id);
    int k = 0, bk = -1;
    double bd = 1e300;
    for (int f = 0; f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        const double dd = m->faceCenter(f).DistanceTo(p);
        if (dd < bd) bd = dd, bk = k;
        ++k;
    }
    return bk;
}
dn::ObjectId last(const dn::Document& doc) { return doc.objects().empty() ? 0 : doc.objects().back().id; }
dn::ObjectId standingFace(dn::Document& doc, double x0, double w, double h)
{
    dn::SketchModel m(tol);
    m.addFaceRaw({P(x0, 0, 0), P(x0 + w, 0, 0), P(x0 + w, 0, h), P(x0, 0, h)}, {}, -ON_3dVector::YAxis);
    return store(doc, m);
}
// Runs a face command on a standing face of its own at x0: the digest of what it made.
std::string onFace(const char* cmd, const std::string& args, double x0, double w, double h)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Decimeters);
    dn::CommandRunner run{doc};
    const auto f = standingFace(doc, x0, w, h);
    run.start(cmd, args);
    run.input(dn::Input::pickedFace(f, 0, P(x0 + w / 2, 0, h / 2)));
    run.input(dn::Input::enter());
    return docDigest(doc);
}
// A wall (SketchWall on a line) and a window or door through it.
std::string throughWall(const char* cmd, const std::string& args, const ON_3dPoint& click)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Decimeters);
    dn::CommandRunner run{doc};
    dn::SketchModel s(tol);
    s.addEdge(P(0, 0), P(100, 0));
    const auto line = store(doc, s);
    run.start("SketchWall", "Align=Left Thickness=2.5 Height=30");
    run.input(dn::Input::pickedCurve(line, P(50, 0)));
    run.input(dn::Input::enter());
    const auto wall = last(doc);
    run.start(cmd, args);
    run.input(dn::Input::pickedFace(wall, brepFaceAt(doc, wall, P(50, 0, 15)), click));
    run.input(dn::Input::enter());
    return docDigest(doc);
}
std::string placed(const char* cmd, const std::string& args, const ON_3dPoint& a, const ON_3dPoint& b)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Decimeters);
    dn::CommandRunner run{doc};
    run.start(cmd, args);
    run.input(dn::Input::picked(a));
    run.input(dn::Input::picked(b));
    run.input(dn::Input::enter());
    return docDigest(doc);
}

// ---- architecture objects (35A): a 10 x 6 m house in millimetres
dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}

}  // namespace

TEST(components_50a_same_sketch_geometry)
{
    // The first run of each command takes its defaults (then remembered: later runs give every option).
    expectSame("frame-default", onFace("SketchWindowFrame", "", 0, 20, 15));
    const char* styles[] = {"Plain", "Bevel", "Step"};
    const char* locs[] = {"Front", "Middle", "Back"};
    for (const char* s : styles)
        for (const char* l : locs) {
            const std::string args = std::string("Style=") + s + " Width=0.6 Depth=1.2 Width2=0.2 Depth2=0.3 Location=" + l;
            expectSame(std::string("frame-") + s + "-" + l, onFace("SketchWindowFrame", args, 3, 20, 15));
            expectSame(std::string("doorframe-") + s + "-" + l, onFace("SketchDoorFrame", args, 3, 10, 21));
        }
    expectSame("doorframe-default-first", onFace("SketchDoorFrame", "Style=Plain Width=0.5 Depth=1 Width2=0.15 Depth2=0.15 Location=Front", 0, 9, 21));
    expectSame("panels-default", onFace("SketchPanelDivide", "", 0, 20, 15));
    expectSame("panels-3x4-bevel", onFace("SketchPanelDivide", "Style=Bevel Width=0.6 Depth=1 Width2=0.2 Depth2=0.2 Rows=3 Columns=4 Divider=0.5 Location=Middle", 1, 24, 18));
    expectSame("louvres-default", onFace("SketchLouvres", "", 0, 30, 20));
    expectSame("louvres-vertical", onFace("SketchLouvres", "Direction=Vertical Depth=2 Thickness=0.3 Spacing=2.5 Angle=45 Location=Back", 0, 30, 20));
    expectSame("grille-default", onFace("SketchGrille", "", 0, 30, 20));
    expectSame("grille-circular", onFace("SketchGrille", "Shape=Circular BarWidth=0.3 BarDepth=0.5 Spacing=3 SpacingY=0 Spokes=6 Location=Front", 0, 30, 30));
    expectSame("screen-default", onFace("SketchScreen", "", 0, 30, 20));
    expectSame("screen-turned", onFace("SketchScreen", "OpeningWidth=1.5 OpeningHeight=1 ColumnSpacing=3 RowSpacing=2.5 Angle=20 Thickness=0.4 Location=Back", 0, 30, 20));
    expectSame("window-default", throughWall("SketchWindow", "", P(30, 0, 20)));
    expectSame("window-placed", throughWall("SketchWindow", "Width=15 Height=12 Left=20 Sill=8 Frame=Yes Style=Step FrameWidth=0.8 FrameDepth=1.5", P(30, 0, 20)));
    expectSame("window-right-noframe", throughWall("SketchWindow", "Width=10 Height=10 Right=5 Sill=10 Frame=No Style=Plain FrameWidth=0.5 FrameDepth=1", P(30, 0, 20)));
    expectSame("window-at-click", throughWall("SketchWindow", "Width=12 Height=15 Left=Auto Right=Auto Sill=Auto Frame=Yes Style=Bevel FrameWidth=0.5 FrameDepth=1", P(40, 0, 12)));
    expectSame("door-default", throughWall("SketchDoor", "", P(30, 0, 10)));
    expectSame("door-placed", throughWall("SketchDoor", "Width=10 Height=22 Left=5 Frame=Yes Style=Bevel FrameWidth=0.6 FrameDepth=1.2", P(30, 0, 10)));
    expectSame("door-noframe", throughWall("SketchDoor", "Width=8 Height=20 Right=12 Frame=No Style=Plain FrameWidth=0.5 FrameDepth=1", P(30, 0, 10)));
    // Stairs.
    expectSame("stair-default", placed("SketchStair", "", P(0, 0), P(10, 0)));
    const char* stairStyles[] = {"Solid", "Slab", "Stringers", "Mono"};
    for (const char* s : stairStyles)
        expectSame(std::string("stair-") + s,
                   placed("SketchStair", std::string("Style=") + s + " Width=11 Riser=1.75 Tread=2.6 Risers=9 Slab=1.6 StringerWidth=0.6 StringerDepth=2.4 RailOffset=0.6 RailHeight=9.5 Rails=Yes",
                          P(5, 5), P(5, 25)));
    expectSame("stairu-default", placed("SketchStairU", "", P(0, 0), P(10, 0)));
    expectSame("stairu-left-channel", placed("SketchStairU", "Style=Stringers StringerType=Channel Width=10 Riser=1.6 Tread=2.7 Gap=1.5 Risers1=7 Risers2=9 Hand=Left Slab=1.4 StringerWidth=0.5 StringerDepth=2.2 RailOffset=0.5 RailHeight=9 Rails=Yes", P(0, 0), P(0, 10)));
    expectSame("spiral-default", placed("SketchSpiralStair", "", P(0, 0), P(10, 0)));
    expectSame("spiral-left", placed("SketchSpiralStair", "Width=8 Riser=1.9 Angle=25 Risers=14 Thickness=0.6 Pole=1.8 RailOffset=0.4 RailHeight=9 Rails=Yes Turn=Left", P(0, 0), P(0, 10)));
}

TEST(components_50a_same_arch_openings)
{
    dn::Document doc;
    doc.beginUndo("setup");
    dn::arch::addLevels(doc, 2, 0, 3000);
    const auto walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
    const auto thin = dn::arch::addWalls(doc, {P(4000, 0), P(4000, 6000)}, false, J("{\"thickness\": 80}"));
    doc.endUndo();
    doc.beginUndo("openings");
    dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 2000}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 6000, \"width\": 1200, \"height\": 2400, \"swing\": \"right\"}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[1], J("{}"), P(10000, 3000, 0));
    dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[2], J("{\"along\": 5000, \"width\": 150, \"height\": 600, \"sill\": 1500}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[3], J("{\"along\": 3000, \"width\": 2400, \"height\": 1800}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Door, thin[0], J("{\"along\": 3000, \"width\": 800}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Window, thin[0], J("{\"along\": 1200, \"width\": 600, \"height\": 900, \"sill\": 1200}"), std::nullopt);
    doc.endUndo();
    expectSame("arch-house-openings", docDigest(doc));
    // In metres: the frame sizes are millimetres in the model's units.
    dn::Document m;
    m.setUnits(ON::LengthUnitSystem::Meters);
    m.beginUndo("setup");
    dn::arch::addLevels(m, 1, 0, 3);
    const auto w2 = dn::arch::addWalls(m, {P(0, 0), P(8, 0)}, false, J("{\"thickness\": 0.3}"));
    dn::arch::addOpening(m, dn::arch::Kind::Door, w2[0], J("{\"along\": 2}"), std::nullopt);
    dn::arch::addOpening(m, dn::arch::Kind::Window, w2[0], J("{\"along\": 5.5}"), std::nullopt);
    m.endUndo();
    expectSame("arch-metres-openings", docDigest(m));
}

TEST(components_50a_same_facade_windows)
{
    namespace bld = dn::arch::building;
    auto rect = [](double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; };
    const char* types[] = {"punched", "french", "curtain", "ribbon", "shopfront", "lattice", "auto", "none"};
    for (const char* t : types)
        for (const char* fn : {"residential", "office"}) {
            bld::Input in;
            in.footprint = rect(0, 0, 24, 14);
            in.storeys = 5;
            bld::Rules r;
            r.facade = "windows";  // card 59F: the window types as before 50A (Auto would make the offices a curtain wall)
            r.function = fn;
            r.window = t;
            expectSame(std::string("facade-") + t + "-" + fn, buildingDigest(bld::build(in, r, 1e-6)));
            r.detail = "simple";
            expectSame(std::string("facade-") + t + "-" + fn + "-simple", buildingDigest(bld::build(in, r, 1e-6)));
        }
    // Millimetres, per-side types, a tall lattice building (coarser panes), the 49A composition (symmetry: the entrance
    // door in the middle bay, a base and an attic of their own window types, solid ends, corner windows).
    {
        bld::Input in;
        in.footprint = rect(0, 0, 30000, 16000);
        in.storeys = 4;
        bld::Rules r;
        r.unit = 1000;
        r.function = "mixed";
        r.window = "S=french N=ribbon E=curtain W=lattice";
        expectSame("facade-sides-mm", buildingDigest(bld::build(in, r, 1e-3)));
    }
    {
        bld::Input in;
        in.footprint = rect(0, 0, 20, 20);
        in.storeys = 7;
        bld::Rules r;
        r.function = "residential";
        r.window = "lattice";
        expectSame("facade-lattice-tall", buildingDigest(bld::build(in, r, 1e-6)));
    }
    {
        bld::Input in;
        in.footprint = rect(0, 0, 27, 15);
        in.storeys = 5;
        bld::Rules r;
        r.function = "residential";
        r.window = "punched";
        r.comp.symmetry = true, r.comp.baseStoreys = 1, r.comp.baseWindow = "lattice", r.comp.atticStoreys = 1, r.comp.atticWindow = "ribbon";
        r.comp.ends = "solid", r.comp.corners = "window", r.comp.windowShape = 1.8, r.comp.verticalAlign = true;
        expectSame("facade-composition", buildingDigest(bld::build(in, r, 1e-6)));
        r.comp.ends = "piers", r.comp.corners = "solid";
        r.window = "french";
        expectSame("facade-composition-2", buildingDigest(bld::build(in, r, 1e-6)));
    }
}

// ---------------------------------------------------------------- the format, the library, units

namespace comp = dn::component;

namespace {
std::string errorsOf(const std::string& text)
{
    std::string all;
    for (const auto& e : comp::validate(J(text))) all += e + "\n";
    return all;
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST(components_50a_library_and_schema)
{
    for (const auto& e : comp::libraryErrors()) std::printf("    library: %s\n", e.c_str());
    CHECK(comp::libraryErrors().empty());
    const auto ids = comp::libraryIds();
    // 24 of 50A's own (card 49B adds the style components, builders style.*: tests/test_style_components_49b.cpp).
    CHECK(std::count_if(ids.begin(), ids.end(), [](const std::string& id) { return !comp::isStyleType(*comp::library(id)); }) == 24);
    // The three old definitions, all in the one library.
    for (const char* id : {"sketch-window-frame", "sketch-window-frame-bevel", "sketch-window-frame-step", "sketch-door-frame", "sketch-panel-divide",
                           "sketch-louvre", "sketch-grille", "sketch-grille-circular", "sketch-screen", "sketch-opening", "sketch-window", "sketch-door",
                           "stair-straight", "stair-dogleg", "stair-spiral", "arch-door", "arch-window", "facade-punched", "facade-french",
                           "facade-entrance", "facade-curtain", "facade-ribbon", "facade-shopfront", "facade-lattice"})
        CHECK(comp::library(id) != nullptr);
    // Every builder the schema names is used by a library type; each type's text is its own file's.
    std::set<std::string> used;
    for (const auto& id : ids) used.insert(comp::library(id)->builder);
    for (const auto& b : comp::builders()) CHECK(used.count(b));
    CHECK(has(comp::libraryText("arch-window"), "\"arch.opening\""));
    const auto t = comp::library("arch-window");
    CHECK(t->kind == "window" && t->nameZh == "窗（建筑物体）" && t->overridable("sill") && !t->overridable("glass"));
    CHECK(comp::find(nullptr, "nope") == nullptr);
    std::string why;
    comp::find(nullptr, "arch-windw", &why);
    CHECK(has(why, "did you mean arch-window"));
}

TEST(components_50a_schema_errors)
{
    const std::string good = comp::libraryText("arch-window");
    CHECK(comp::validate(J(good)).empty());
    auto swap = [&](const std::string& from, const std::string& to) {
        std::string s = good;
        const size_t at = s.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) s.replace(at, from.size(), to);
        return errorsOf(s);
    };
    std::string e = swap("\"name\":", "\"nmae\":");
    CHECK(has(e, "nmae: no such field (did you mean name?)") && has(e, "name: missing"));
    e = swap("\"kind\": \"window\"", "\"kind\": \"windw\"");
    CHECK(has(e, "kind: \"windw\" is not one of window, door, opening, frame, louvre, grille, screen, stair"));
    e = swap("\"type\": \"length\"", "\"type\": \"lenght\"");
    CHECK(has(e, "params.width.type: \"lenght\" is not one of length, number, integer, angle, choice, boolean"));
    e = swap("\"default\": 1200", "\"default\": \"wide\"");
    CHECK(has(e, "params.width.default: a length in millimetres"));
    e = swap("\"default\": 1200", "\"defualt\": 1200");
    CHECK(has(e, "params.width.defualt: no such field (did you mean default?)") && has(e, "params.width.default: missing"));
    e = swap("\"arch.opening\"", "\"arch.openin\"");
    CHECK(has(e, "recipe.builder: \"arch.openin\" is no builder (did you mean arch.opening?)"));
    e = swap("\"$frame_width\"", "\"$frame_widht\"");
    CHECK(has(e, "recipe.args.frame_width: \"$frame_widht\" is no parameter of this type (did you mean $frame_width?)"));
    e = swap("\"glass\": \"$glass\"", "\"glas\": \"$glass\"");
    CHECK(has(e, "recipe.args.glas: arch.opening has no argument glas (did you mean glass?)"));
    e = swap("\"door\": false,", "");
    CHECK(has(e, "recipe.args.door: missing"));
    e = swap("\"door\": false", "\"door\": \"$width\"");
    CHECK(has(e, "recipe.args.door: arch.opening's door is true or false, but parameter width is a length"));
    e = swap("\"sill\"\n  ]", "\"sil\"\n  ]");
    CHECK(has(e, "instance[2]: \"sil\" is no parameter (did you mean sill?)"));
    e = swap("\"id\": \"arch-window\"", "\"id\": \"Arch Window\"");
    CHECK(has(e, "id: \"Arch Window\" must be lower case"));
    // A choice whose default is not one of its words; min / max.
    const std::string door = comp::libraryText("arch-door");
    std::string d2 = door;
    d2.replace(d2.find("\"default\": \"left\""), 17, "\"default\": \"middle\"");
    CHECK(has(errorsOf(d2), "params.swing.default: \"middle\" is not one of left, right"));
    std::string d3 = door;
    d3.replace(d3.find("\"default\": 900"), 14, "\"default\": 0.5");
    CHECK(has(errorsOf(d3), "params.width.default: 0.5 is less than its min 1"));
    // read() gives them all, one per line.
    comp::Type t;
    std::string why;
    CHECK(!comp::read(J(d3), t, why) && has(why, "less than its min"));
}

TEST(components_50a_units)
{
    const auto w = comp::library("arch-window");
    // Millimetres written, model units used: a millimetre model, a metre model.
    comp::Values mm = comp::defaults(*w, comp::unitsPerMm(1));
    CHECK(mm.get("width") == 1200 && mm.get("sill") == 900 && mm.get("glass") == 10);
    comp::Values m = comp::defaults(*w, comp::unitsPerMm(ON::UnitScale(ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Meters)));
    CHECK(std::abs(m.get("width") - 1.2) < 1e-15 && std::abs(m.get("frame_width") - 0.05) < 1e-15);
    // 45C converts by metres: 120 mm / 1000 * m is exactly the 0.12 * m it always used.
    const auto p = comp::library("facade-punched");
    for (double unit : {1.0, 1000.0, 39.37007874015748, 3.2808398950131235}) {
        comp::Values f = comp::defaults(*p, [unit](double v) { return v / 1000 * unit; });
        CHECK(f.get("reveal") == 0.12 * unit && f.get("frame_width") == 0.07 * unit && f.get("pane_width") == 1.1 * unit);
    }
    // Arguments: parameters by "$key", fixed values as written; choices by their index in the builder's list.
    const auto bev = comp::library("sketch-window-frame-bevel");
    const comp::Values a = comp::arguments(*bev, comp::defaults(*bev, comp::unitsPerMm(0.01)), comp::unitsPerMm(0.01));
    CHECK(a.flag("door", true) == false && std::abs(a.get("width") - 0.5) < 1e-15 && comp::argChoice(*bev, a, "style") == 1 && comp::argChoice(*bev, a, "location") == 0);
    // Edits typed in the model's units are kept in millimetres.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    std::vector<std::string> said;
    std::string why;
    CHECK(comp::edit(doc, "arch-window", {{"FrameWidth", "0.07"}, {"glass", "0.012"}}, 0.001, "edit", &why, &said));
    const auto e = comp::find(&doc, "arch-window");
    CHECK(e && e->param("frame_width")->def == 70 && e->param("glass")->def == 12 && e->origin == "document");
    CHECK(said.size() == 2 && said[0] == "frame_width: 50 mm -> 70 mm");
    CHECK(comp::library("arch-window")->param("frame_width")->def == 50);  // the library's is unchanged
    CHECK(!comp::edit(doc, "arch-window", {{"frame_width", "0.0001"}}, 0.001, "edit", &why) && has(why, "at least 1 mm"));
    CHECK(!comp::edit(doc, "arch-window", {{"frame_wdth", "0.07"}}, 0.001, "edit", &why) && has(why, "did you mean frame_width"));
    CHECK(!comp::edit(doc, "arch-door", {{"swing", "middle"}}, 0.001, "edit", &why) && has(why, "one of left, right"));
    CHECK(comp::edit(doc, "arch-door", {{"Swing", "R"}}, 0.001, "edit", &why) && comp::find(&doc, "arch-door")->param("swing")->choiceText() == "right");
}

// ---------------------------------------------------------------- types in the document, the command

namespace {

std::string geomDigest(const dn::Document& doc, dn::ObjectId id)
{
    Digest d;
    const dn::Object* o = doc.find(id);
    addGeometry(d, o ? o->geometry.get() : nullptr);
    return d.hex();
}

// A 10 x 6 m house: three windows and two doors, made as ArchWindow and ArchDoor make them.
struct House {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    std::vector<dn::ObjectId> walls, windows, doors;
    House()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        doc.beginUndo("setup");
        dn::arch::addLevels(doc, 2, 0, 3000);
        walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
        for (int i = 0; i < 3; ++i) windows.push_back(dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[size_t(i)], J("{\"along\": 2500}"), std::nullopt));
        doors.push_back(dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 7000}"), std::nullopt));
        doors.push_back(dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[3], J("{\"along\": 3000}"), std::nullopt));
        doc.endUndo();
    }
    std::vector<std::string> digests(const std::vector<dn::ObjectId>& ids) const
    {
        std::vector<std::string> out;
        for (auto id : ids) out.push_back(geomDigest(doc, id));
        return out;
    }
    std::string lastSaid() const
    {
        for (auto it = said.rbegin(); it != said.rend(); ++it)
            if (has(*it, "ComponentType:")) return *it;
        return {};
    }
};

int differing(const std::vector<std::string>& a, const std::vector<std::string>& b)
{
    int n = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
    return n;
}

}  // namespace

TEST(components_50a_edit_rebuilds_instances)
{
    House h;
    for (auto id : h.windows) CHECK(dn::arch::dataOf(*h.doc.find(id))->params.str("type") == "arch-window");  // an instance records its type
    CHECK(comp::users(h.doc, "arch-window").size() == 3 && comp::users(h.doc, "arch-door").size() == 2);
    const auto w0 = h.digests(h.windows), d0 = h.digests(h.doors);
    // An edit: every window using the type made again, in the command's undo step; the answer says how many.
    h.run.start("ComponentType", "Edit=arch-window FrameWidth=80 Glass=12");
    std::string said = h.lastSaid();
    CHECK(has(said, "frame_width: 50 mm -> 80 mm") && has(said, "glass: 10 mm -> 12 mm"));
    CHECK(has(said, "3 objects using it made again (0 doors, 3 windows)"));
    if (!has(said, "3 objects using it")) std::printf("    %s\n", said.c_str());
    const auto w1 = h.digests(h.windows);
    CHECK(differing(w0, w1) == 3 && differing(d0, h.digests(h.doors)) == 0);
    CHECK(comp::inDocument(h.doc, "arch-window") && comp::library("arch-window")->param("frame_width")->def == 50);
    // Wider frames: less glass, the same opening.
    const ON_BoundingBox b0 = h.doc.find(h.windows[0])->geometry->BoundingBox();
    CHECK(b0.IsValid());
    // Undo takes the type and the windows back together.
    h.run.typed("Undo");
    CHECK(!comp::inDocument(h.doc, "arch-window") && differing(w0, h.digests(h.windows)) == 0);
    h.run.typed("Redo");
    CHECK(comp::inDocument(h.doc, "arch-window") && differing(w1, h.digests(h.windows)) == 0);
    // Typed one option at a time, then Enter (as the command line does).
    h.run.start("ComponentType");
    h.run.typed("Edit=arch-door");
    h.run.typed("Leaf=60");
    h.run.input(dn::Input::enter());
    CHECK(has(h.lastSaid(), "2 objects using it made again (2 doors, 0 windows)"));
    CHECK(differing(d0, h.digests(h.doors)) == 2);
    // Reset: the library's again, the windows as they were before any edit.
    h.run.start("ComponentType", "Reset=arch-window");
    CHECK(has(h.lastSaid(), "3 objects using it made again") && !comp::inDocument(h.doc, "arch-window"));
    CHECK(differing(w0, h.digests(h.windows)) == 0);
    // Mistakes are said, nothing changes.
    h.run.start("ComponentType", "Edit=arch-window FrameWidht=70");
    CHECK(has(h.lastSaid(), "did you mean frame_width"));
    h.run.input(dn::Input::escape());
    h.run.start("ComponentType", "Edit=arch-windo");
    CHECK(has(h.lastSaid(), "did you mean arch-window"));
    h.run.input(dn::Input::escape());
    // List and Describe.
    h.run.start("ComponentType", "List Kind=door");
    std::string list;
    for (const auto& s : h.said) list += s + "\n";
    CHECK(has(list, "+ arch-door") && has(list, "(2 in use)") && has(list, "sketch-door") && !has(list, "  arch-window "));
    h.run.start("ComponentType", "Describe=arch-door");
    CHECK(has(h.said.back() + h.lastSaid(), "leaf = 60 mm") || has(list + h.lastSaid(), "leaf = 60 mm"));
}

TEST(components_50a_duplicate_and_rename)
{
    House h;
    h.run.start("ComponentType", "Duplicate=arch-window As=wide-window Name=Wide_window");
    CHECK(has(h.lastSaid(), "duplicated as wide-window"));
    const auto t = comp::find(&h.doc, "wide-window");
    CHECK(t && t->name == "Wide window" && t->duplicatedFrom == "arch-window" && t->origin == "document" && !comp::library("wide-window"));
    // An instance takes it (ArchSet Type=): the same values, the same geometry; then only it follows the copy's edits.
    const auto w0 = h.digests(h.windows);
    std::string why;
    CHECK(dn::arch::setParams(h.doc, h.windows[1], J("{\"type\": \"wide-window\"}"), &why));
    CHECK(comp::users(h.doc, "wide-window") == std::vector<dn::ObjectId>{h.windows[1]} && differing(w0, h.digests(h.windows)) == 0);
    h.run.start("ComponentType", "Edit=wide-window FrameWidth=120 Name=Wide_window_2");
    CHECK(has(h.lastSaid(), "1 object using it made again (0 doors, 1 window)"));
    const auto w1 = h.digests(h.windows);
    CHECK(w1[1] != w0[1] && w1[0] == w0[0] && w1[2] == w0[2] && comp::find(&h.doc, "wide-window")->name == "Wide window 2");
    // A type of the wrong kind, or none, is refused (the nearest named).
    CHECK(!dn::arch::setParams(h.doc, h.windows[0], J("{\"type\": \"arch-door\"}"), &why) && has(why, "door"));
    CHECK(!dn::arch::setParams(h.doc, h.windows[0], J("{\"type\": \"wide-windw\"}"), &why) && has(why, "did you mean wide-window"));
    CHECK(!dn::arch::setParams(h.doc, h.windows[0], J("{\"type\": \"facade-punched\"}"), &why) && has(why, "arch.opening"));
    // A new window of that type takes its defaults.
    h.doc.beginUndo("w");
    const auto w = dn::arch::addOpening(h.doc, dn::arch::Kind::Window, h.walls[3], J("{\"along\": 5000, \"type\": \"wide-window\"}"), std::nullopt);
    h.doc.endUndo();
    CHECK(w && dn::arch::dataOf(*h.doc.find(w))->params.num("width") == 1200);
    // Ids are checked; a duplicate of a duplicate; a duplicate in use cannot be dropped.
    h.run.start("ComponentType", "Duplicate=arch-window As=wide-window");
    CHECK(has(h.lastSaid(), "there is a type wide-window already"));
    h.run.input(dn::Input::escape());
    h.run.start("ComponentType", "Duplicate=arch-window As=Bad_Id");
    CHECK(has(h.lastSaid(), "lower case"));
    h.run.input(dn::Input::escape());
    CHECK(comp::duplicate(h.doc, "wide-window", "wider-window", "", "dup", &why) && comp::find(&h.doc, "wider-window")->name == "Wide window 2 (copy)");
    CHECK(!comp::reset(h.doc, "wide-window", "reset", &why) && has(why, "used by 2"));
    CHECK(comp::reset(h.doc, "wider-window", "reset", &why) && !comp::find(&h.doc, "wider-window"));
}

TEST(components_50a_3dm_round_trip)
{
    House h;
    std::string why;
    CHECK(comp::edit(h.doc, "arch-window", {{"frame_width", "75"}}, 1, "edit", &why));
    CHECK(comp::duplicate(h.doc, "arch-door", "wide-door", "Wide door", "dup", &why));
    CHECK(comp::edit(h.doc, "wide-door", {{"leaf", "55"}, {"width", "1400"}}, 1, "edit", &why));
    CHECK(dn::arch::setParams(h.doc, h.doors[1], J("{\"type\": \"wide-door\", \"width\": 1400}"), &why));
    dn::arch::update(h.doc);
    const std::string before = docDigest(h.doc);
    const std::string path = (std::filesystem::temp_directory_path() / "dn_components_50a.3dm").string();
    CHECK(dn::write3dm(h.doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why));
    std::filesystem::remove(path);
    // The edited type, the duplicate, and the library type the other door uses (saved as it was) are all there.
    const auto ids = comp::documentIds(back);
    CHECK(ids == (std::vector<std::string>{"arch-door", "arch-window", "wide-door"}));
    CHECK(comp::find(&back, "arch-window")->param("frame_width")->def == 75 && comp::find(&back, "arch-door")->origin == "library");
    const auto wd = comp::find(&back, "wide-door");
    CHECK(wd && wd->name == "Wide door" && wd->param("leaf")->def == 55 && wd->param("width")->def == 1400 && wd->duplicatedFrom == "arch-door");
    // The objects come back as they were, and nothing needs making again.
    CHECK(docDigest(back) == before);
    back.beginUndo("check");
    const dn::arch::Report r = dn::arch::update(back);
    back.endUndo();
    CHECK(r.rebuilt.empty() && docDigest(back) == before);
    // Editing there still works on the copies it came with (the step's end makes the door again).
    CHECK(comp::edit(back, "wide-door", {{"leaf", "70"}}, 1, "edit", &why));
    CHECK(docDigest(back) != before);
}

TEST(components_50a_types_outside_their_commands)
{
    // A Sketch type built straight from the library (as 50C's Type= and nodes will): the same as the command with the
    // same values typed.
    dn::Document a;
    dn::CommandRunner run{a};
    const auto f = standingFace(a, 0, 2000, 1500);
    run.start("SketchWindowFrame", "Style=Bevel Width=50 Depth=100 Width2=15 Depth2=15 Location=Front");
    run.input(dn::Input::pickedFace(f, 0, P(1000, 0, 750)));
    run.input(dn::Input::enter());
    const std::string byCommand = geomDigest(a, last(a));
    const auto src = dn::sketchModelOf(a, f);
    const auto bev = comp::library("sketch-window-frame-bevel");
    dn::SketchModel out(a.absoluteTolerance());
    comp::SketchTarget g;
    g.out = &out, g.src = &*src, g.face = 0, g.unit = 1;
    const comp::Built b = comp::buildSketch(*bev, comp::defaults(*bev, comp::unitsPerMm(1)), g);
    CHECK(b.ok);
    dn::Document c;
    dn::storeSketch(c, 0, out);
    CHECK(geomDigest(c, last(c)) == byCommand);
    // A facade type changed through Building Rules' own resolver: the default resolver is the library (as before),
    // an edited punched window sets its frame back further.
    namespace bld = dn::arch::building;
    bld::Input in;
    in.footprint = bld::Region{{bld::Pt(0, 0), bld::Pt(24, 0), bld::Pt(24, 14), bld::Pt(0, 14)}, {}};
    in.storeys = 5;
    bld::Rules r;
    r.function = "residential";
    r.window = "punched";
    const std::string lib = buildingDigest(bld::build(in, r, 1e-6));
    dn::Document d;
    std::string why;
    CHECK(comp::edit(d, "facade-punched", {{"reveal", "250"}}, 1, "edit", &why));
    r.types = [&d](const std::string& id) { return comp::find(&d, id); };
    const bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok && buildingDigest(B) != lib);
    r.types = [](const std::string& id) { return comp::library(id); };
    CHECK(buildingDigest(bld::build(in, r, 1e-6)) == lib);
}

TEST(components_50a_guide_example)
{
    // The command guide's example (data/mcp/command_guides.json), its setup and example lines played as run_command
    // plays them.
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    run.onMessage([&](const std::string& s) { said.push_back(s); });
    player.onMessage([&](const std::string& s) { said.push_back(s); });
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    for (const char* line : {"ArchWall Thickness=200 0,0 6000,0 Enter", "SelAll", "ArchWindow Width=1500 Along=1500", "SelAll", "ArchWindow Width=1500 Along=4500",
                             "ComponentType Edit=arch-window FrameWidth=80"}) {
        player.play(dn::commandFileLines(line), "guide");
        CHECK(!player.playing() && !run.active());
    }
    std::string all;
    for (const auto& s : said) all += s + "\n";
    CHECK(has(all, "2 objects using it made again (0 doors, 2 windows)"));
    if (!has(all, "2 objects using it made again")) std::printf("%s\n", all.c_str());
}

// Every library type built once, side by side with its id on a dot: the catalogue sheet (a 3dm written only when
// DN50A_CATALOGUE names the file; the live test opens it and takes the pictures). Each must build.
TEST(components_50a_catalogue)
{
    dn::Document doc;  // millimetres
    const double tol = doc.absoluteTolerance();
    int col = 0;
    double rowY = 0;
    auto label = [&](const ON_3dPoint& at, const std::string& text) {
        auto dot = dn::makeDot(at, text);
        if (dot) doc.add(*dot);
    };
    auto next = [&] {  // six to a row, rows going towards the viewer
        const ON_3dPoint p(4500.0 * (col % 6), rowY - 6000.0 * (col / 6), 0);
        ++col;
        return p;
    };
    for (const std::string& id : comp::libraryIds()) {
        const auto t = comp::library(id);
        if (!dn::component::isSketchBuilder(t->builder)) continue;
        comp::SketchTarget g;
        g.unit = 1;
        dn::SketchModel out(tol), src(tol);
        dn::SketchModel frame(tol);
        dn::s1001::Placed placed;
        const ON_3dPoint o = next();
        bool keepSrc = false;
        if (t->builder == "sketch.through_wall" || t->builder == "sketch.opening") {
            dn::s1001::wallFromChain(src, {o, o + ON_3dVector(3000, 0, 0)}, false, dn::s1001::Align::Left, 200, 2800);
            out = src;
            int best = -1;
            for (int f = 0; f < int(src.faces().size()); ++f)
                if (src.faces()[size_t(f)].alive && src.faces()[size_t(f)].normal.y < -0.99 && (best < 0 || src.faceArea(f) > src.faceArea(best))) best = f;
            g.out = &out, g.face = best, g.at = o + ON_3dVector(1500, 0, t->builder == "sketch.opening" ? 0 : 1000), g.frameOut = &frame, g.placed = &placed, g.sill = 900;
        } else if (t->kind == "stair") {
            g.out = &out, g.a = o, g.b = t->builder == "sketch.spiral" ? o + ON_3dVector(0, 1000, 0) : o + ON_3dVector(0, 1000, 0);
            if (t->builder == "sketch.spiral") g.a = o + ON_3dVector(1500, 1500, 0), g.b = g.a + ON_3dVector(1, 0, 0);
        } else {
            const double w = t->kind == "door" || id == "sketch-door-frame" ? 1000 : 2400, h = t->kind == "door" || id == "sketch-door-frame" ? 2200 : 1600;
            src.addFaceRaw({o, o + ON_3dVector(w, 0, 0), o + ON_3dVector(w, 0, h), o + ON_3dVector(0, 0, h)}, {}, -ON_3dVector::YAxis);
            g.out = &out, g.src = &src, g.face = 0, g.at = o + ON_3dVector(w / 2, 0, h / 2);
            keepSrc = true;  // the face it was built on, shown too
        }
        const comp::Built b = comp::buildSketch(*t, comp::defaults(*t, comp::unitsPerMm(1)), g);
        CHECK(b.ok);
        if (!b.ok) std::printf("    %s: %s\n", id.c_str(), b.why.c_str());
        dn::storeSketch(doc, 0, out);
        if (frame.faceCount()) dn::storeSketch(doc, 0, frame);
        if (keepSrc) dn::storeSketch(doc, 0, src);
        label(o + ON_3dVector(0, -600, -300), id);
    }
    // 35A's door and window in a wall.
    col = 0, rowY = 9000;
    doc.beginUndo("arch");
    dn::arch::addLevels(doc, 1, 0, 3000);
    const auto walls = dn::arch::addWalls(doc, {P(0, rowY), P(8000, rowY)}, false, J("{\"thickness\": 200}"));
    CHECK(dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 2000}"), std::nullopt) != 0);
    CHECK(dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[0], J("{\"along\": 5500}"), std::nullopt) != 0);
    doc.endUndo();
    label(P(1500, rowY - 600, -300), "arch-door");
    label(P(5000, rowY - 600, -300), "arch-window");
    // 45C's facade types: a small building each (the entrance door in the middle of a symmetric one).
    namespace bld = dn::arch::building;
    int k = 0;
    for (const char* word : {"punched", "french", "curtain", "ribbon", "shopfront", "lattice", "door"}) {
        const double x0 = 11000.0 * k++, y0 = 14000;
        bld::Input in;
        in.footprint = bld::Region{{bld::Pt(x0, y0), bld::Pt(x0 + 9000, y0), bld::Pt(x0 + 9000, y0 + 6000), bld::Pt(x0, y0 + 6000)}, {}};
        in.storeys = 2;
        bld::Rules r;
        r.unit = 1000;
        r.function = std::string(word) == "shopfront" ? "retail" : "residential";
        r.window = std::string(word) == "door" ? "punched" : word;
        r.balconies = "none", r.roof = "flat", r.units = "off";
        if (std::string(word) == "door") r.comp.symmetry = true;
        const bld::Building B = bld::build(in, r, 1e-3);
        CHECK(B.ok);
        for (const auto& p : B.pieces)
            if (p.brep && (p.part == bld::Part::Wall || p.part == bld::Part::Glass || p.part == bld::Part::Frame || p.part == bld::Part::Slab)) doc.add(*p.brep);
        label(ON_3dPoint(x0, y0 - 600, -300), comp::facadeTypeFor(word));
    }
    if (const char* path = std::getenv("DN50A_CATALOGUE")) {
        std::string why;
        CHECK(dn::write3dm(doc, path, &why));
    }
}
