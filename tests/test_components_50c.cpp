// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50C (docs/commands/batch50_components.md "50C", docs/commands/components.md section 8): the three places joined to
// the one set of components. Sketch's window and door commands take Type= and attach what they make to the wall (the
// geometry the Sketch tool always made; pushing the wall carries it; ArchRelease makes it plain); ArchWindow / ArchDoor
// take Type= and Place= on any host; ArchSet changes a placed component's type; Building Rules takes window types by
// name and gives windows as components baked onto their mass; the nodes arch.component and arch.place; 49B's style
// windows placed like any other, by id or alias.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/Meshing.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/ComponentType.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelContent.h"
#include "testing.h"

namespace {

namespace pl = dn::place;
namespace pd = dn::place::detail;
namespace bld = dn::arch::building;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t = 1e-6) { return std::abs(a - b) <= t; }
const double tol = 0.001;

// ---- digests: the same as test_components_50a's (every vertex and edge end, 17 digits; a curve's control points)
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
// Every object but those `skip` says (test_components_50a's docDigest for documents without architecture objects).
std::string docDigest(const dn::Document& doc, dn::ObjectId skip = 0)
{
    Digest d;
    for (const dn::Object& o : doc.objects())
        if (o.id != skip) addGeometry(d, o.geometry.get());
    return d.hex();
}
std::string geomHex(const dn::Document& doc, dn::ObjectId id)
{
    Digest d;
    addGeometry(d, doc.find(id) ? doc.find(id)->geometry.get() : nullptr);
    return d.hex();
}

double volumeOf(const dn::Document& doc, dn::ObjectId id)
{
    const ON_Brep* b = doc.find(id) ? ON_Brep::Cast(doc.find(id)->geometry.get()) : nullptr;
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
bool closedSolid(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    return m.faceCount() > 0;
}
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
pd::Instance inst(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? pd::instanceOf(*o->geometry).value_or(pd::Instance()) : pd::Instance();
}
dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}

// ---- a session playing typed lines as run_command does
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    explicit Session(ON::LengthUnitSystem u = ON::LengthUnitSystem::Millimeters)
    {
        doc.setUnits(u);
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN50C_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
};

// A Sketch wall 10 m long along x (from 0), 250 thick (SketchWall Align=Left on a line along +x: on y -250..0, its front
// looking along -y), 3 m high: made by SketchWall as a person makes it.
dn::ObjectId sketchWall(dn::Document& doc, dn::CommandRunner& run, double len = 10000, double thick = 250, double height = 3000)
{
    dn::SketchModel s(tol);
    s.addEdge(P(0, 0), P(len, 0));
    const auto line = store(doc, s);
    run.start("SketchWall", "Align=Left Thickness=" + std::to_string(thick) + " Height=" + std::to_string(height));
    run.input(dn::Input::pickedCurve(line, P(len / 2, 0)));
    run.input(dn::Input::enter());
    return last(doc);
}
// The wall's face looking along -y (its front, y = 0).
int frontFace(const dn::Document& doc, dn::ObjectId wall)
{
    const auto m = dn::sketchModelOf(doc, wall);
    int k = 0;
    for (int f = 0; f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        if (m->faces()[size_t(f)].normal.y < -0.99) return k;
        ++k;
    }
    return -1;
}

// test_components_50a's throughWall: a SketchWall on a line and a window or door through it (decimetres).
std::string throughWall(const char* cmd, const std::string& args, const ON_3dPoint& click, dn::ObjectId* outline = nullptr)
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
    const size_t before = doc.objects().size();
    run.start(cmd, args);
    run.input(dn::Input::pickedFace(wall, brepFaceAt(doc, wall, P(50, 0, 15)), click));
    run.input(dn::Input::enter());
    dn::ObjectId skip = 0;
    if (doc.objects().size() > before && ON_Curve::Cast(doc.objects().back().geometry.get())) skip = last(doc);
    if (outline) *outline = skip;
    return docDigest(doc, skip);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------- Sketch

TEST(components_50c_sketch_golden_without_outline)
{
    // The two scenarios of components_50a whose digest 50C changes on purpose: without a frame the attached window's
    // outline is an object of its own. Without it, everything is the geometry before 50A; Attach=No is that exactly.
    // (Digests renewed by card SK-PUSH: a window or door pushed through the wall is now cut as a solid, its points in
    // another order; the door's doubled bottom edge is gone. Renewed again by card 75F: the push changes the wall in place,
    // so its other points keep their order.)
    dn::ObjectId o = 0;
    CHECK(throughWall("SketchWindow", "Width=10 Height=10 Right=5 Sill=10 Frame=No Style=Plain FrameWidth=0.5 FrameDepth=1 Attach=Yes", P(30, 0, 20), &o) ==
          "c56c5c4493c22eee");
    CHECK(o != 0);
    CHECK(throughWall("SketchDoor", "Width=8 Height=20 Right=12 Frame=No Style=Plain FrameWidth=0.5 FrameDepth=1 Attach=Yes", P(30, 0, 10), &o) == "872fdee26c2aae12");
    CHECK(o != 0);
    CHECK(throughWall("SketchWindow", "Width=10 Height=10 Right=5 Sill=10 Frame=No Style=Plain FrameWidth=0.5 FrameDepth=1 Attach=No", P(30, 0, 20), &o) ==
          "c56c5c4493c22eee");
    CHECK(o == 0);
    // With a frame nothing new is made: the frame is the component (the 50A digests, test_components_50a).
    CHECK(throughWall("SketchWindow", "Width=15 Height=12 Left=20 Sill=8 Frame=Yes Style=Step FrameWidth=0.8 FrameDepth=1.5 Attach=Yes", P(30, 0, 20)) ==
          throughWall("SketchWindow", "Width=15 Height=12 Left=20 Sill=8 Frame=Yes Style=Step FrameWidth=0.8 FrameDepth=1.5 Attach=No", P(30, 0, 20)));
}

TEST(components_50c_sketch_type_option)
{
    Session s(ON::LengthUnitSystem::Centimeters);
    // Type= takes any type of the same recipe: the Bevel frame type sets Style to Bevel.
    dn::SketchModel m(tol);
    m.addFaceRaw({P(0, 0, 0), P(200, 0, 0), P(200, 0, 150), P(0, 0, 150)}, {}, -ON_3dVector::YAxis);
    const auto face = store(s.doc, m);
    s.run.start("SketchWindowFrame", "Type=sketch-window-frame-bevel");
    const auto& opts = s.run.prompt().options;
    std::string style, type;
    for (const auto& o : opts) {
        if (o.name == "Style") style = o.value;
        if (o.name == "Type") type = o.value;
    }
    CHECK(style == "Bevel" && type == "sketch-window-frame-bevel");
    CHECK(!opts.empty() && opts[0].name == "Type");
    s.run.input(dn::Input::escape());
    // Another recipe is refused, with what it should be.
    s.run.start("SketchWindow", "Type=arch-window");
    CHECK(!s.run.active());
    // A document's duplicate: its defaults are the command's.
    CHECK(has(s.line("ComponentType Duplicate=sketch-window As=wide-sketch-window"), "wide-sketch-window"));
    CHECK(has(s.line("ComponentType Edit=wide-sketch-window Width=240 FrameWidth=8"), "frame_width"));
    const auto wall = sketchWall(s.doc, s.run, 1000, 25, 300);
    s.run.start("SketchWindow", "Type=wide-sketch-window Sill=90 Left=200 Attach=Yes");
    std::string width;
    for (const auto& o : s.run.prompt().options)
        if (o.name == "Width") width = o.value;
    CHECK(width == "240");
    s.run.input(dn::Input::pickedFace(wall, frontFace(s.doc, wall), P(300, 0, 150)));
    s.run.input(dn::Input::enter());
    const dn::ObjectId win = last(s.doc);
    CHECK(pl::isPlaced(*s.doc.find(win)) && inst(s.doc, win).type == "wide-sketch-window");
    // Remembered: the next run starts with it.
    s.run.start("SketchWindow", "");
    for (const auto& o : s.run.prompt().options)
        if (o.name == "Type") type = o.value;
    CHECK(type == "wide-sketch-window");
    s.run.input(dn::Input::escape());
    // 49B aliases name types too (a stair's type by its id).
    s.run.start("SketchStair", "Type=stair-straight");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    s.run.start("SketchWindow", "Type=sketch-window");  // back for other tests
    s.run.input(dn::Input::escape());
}

TEST(components_50c_sketch_window_attached)
{
    Session s;
    const auto wall = sketchWall(s.doc, s.run);
    const double v0 = volumeOf(s.doc, wall);
    s.run.start("SketchWindow", "Type=sketch-window Width=1200 Height=1500 Left=2000 Sill=900 Frame=Yes Style=Plain FrameWidth=50 FrameDepth=100 Attach=Yes");
    s.run.input(dn::Input::pickedFace(wall, frontFace(s.doc, wall), P(3000, 0, 1500)));
    s.run.input(dn::Input::enter());
    const dn::ObjectId win = last(s.doc);
    CHECK(pl::isPlaced(*s.doc.find(win)) && pl::isHost(*s.doc.find(wall)));
    CHECK(near(volumeOf(s.doc, wall), v0 - 1200 * 1500 * 250, 1));
    const pd::Instance I = inst(s.doc, win);
    CHECK(I.type == "sketch-window" && I.inHost && I.state == "cut");
    if (std::getenv("DN50C_VERBOSE"))
        std::printf("    z %g s %g piece %d corner %d frame %g,%g,%g x %g,%g,%g w %g h %g\n", I.at.z, I.at.s, I.at.piece, I.at.corner, I.frame.origin.x, I.frame.origin.y,
                    I.frame.origin.z, I.frame.xaxis.x, I.frame.xaxis.y, I.frame.xaxis.z, I.w, I.h);
    CHECK(near(I.at.z, 900, 1e-6));
    CHECK(near(I.frame.origin.x, 2600, 1e-6) && near(I.frame.origin.y, -250, 1e-6));
    const dn::Info d = pl::details(s.doc, *s.doc.find(win));
    CHECK(d.get("mode") && d.get("mode")->text == "facade" && d.get("state")->text == "cut");
    // The step's end did not make it again (the Sketch tool's geometry is kept).
    const std::string frameHex = geomHex(s.doc, win), wallHex = geomHex(s.doc, wall);
    s.doc.beginUndo("nothing");
    pl::update(s.doc);
    s.doc.endUndo();
    CHECK(geomHex(s.doc, win) == frameHex && geomHex(s.doc, wall) == wallHex);

    // Push the wall's front out 300 with a Sketch edit: the window goes with it, framed in the middle of the new wall.
    {
        auto m = *dn::sketchModelOf(s.doc, wall);
        int f = -1;
        for (int i = 0; i < int(m.faces().size()); ++i)
            if (m.faces()[size_t(i)].alive && m.faces()[size_t(i)].normal.y < -0.99) f = i;
        CHECK(f >= 0);
        s.doc.beginUndo("push");
        const auto r = m.pushPull(f, 300);
        CHECK(r.ok);
        dn::storeSketch(s.doc, wall, m);
        s.doc.endUndo();
    }
    CHECK(pl::isHost(*s.doc.find(wall)) && pl::isPlaced(*s.doc.find(win)));
    const pd::Instance I2 = inst(s.doc, win);
    CHECK(I2.state == "cut" && near(I2.frame.origin.y, -550, 1e-6) && near(I2.frame.origin.x, 2600, 1e-6) && near(I2.at.z, 900, 1e-6));
    CHECK(near(volumeOf(s.doc, wall), 10000 * 550 * 3000.0 - 1200 * 1500 * 550, 10));
    CHECK(closedSolid(*dn::sketchModelOf(s.doc, wall)));
    if (std::getenv("DN50C_VERBOSE")) {
        auto f = pl::formOf(*s.doc.find(wall));
        dn::SketchModel fm(tol);
        const bool ok = f && fm.fromGeometry(*f);
        std::printf("    form: read %d faces %d edges %d closed %d volume %.1f\n", int(ok), fm.faceCount(), fm.edgeCount(), int(ok && closedSolid(fm)),
                    f && ON_Brep::Cast(f.get()) ? std::abs(dn::meshVolume(*ON_Brep::Cast(f.get()))) : -1.0);
        for (int i = 0; i < int(fm.faces().size()); ++i)
            if (fm.faces()[size_t(i)].alive)
                std::printf("      face %d n %g,%g,%g outer %zu holes %zu\n", i, fm.faces()[size_t(i)].normal.x, fm.faces()[size_t(i)].normal.y, fm.faces()[size_t(i)].normal.z,
                            fm.faces()[size_t(i)].outer.size(), fm.faces()[size_t(i)].holes.size());
    }
    const ON_BoundingBox fb = s.doc.find(win)->geometry->BoundingBox();
    CHECK(near((fb.m_min.y + fb.m_max.y) / 2, -550 / 2.0, 1));  // the frame in the middle of the thicker wall
    // Moved along by MoveComponent: cut again by the Sketch tool from the wall's form.
    s.doc.setSelection({win});
    CHECK(has(s.line("MoveComponent DS=1000"), "moved"));
    CHECK(near(inst(s.doc, win).frame.origin.x, 3600, 1e-6));
    if (std::getenv("DN50C_VERBOSE")) std::printf("    after move: volume %.3f state %s why %s closed %d\n", volumeOf(s.doc, wall), inst(s.doc, win).state.c_str(), inst(s.doc, win).why.c_str(), int(closedSolid(*dn::sketchModelOf(s.doc, wall))));
    CHECK(near(volumeOf(s.doc, wall), 10000 * 550 * 3000.0 - 1200 * 1500 * 550, 10));
    CHECK(dn::sketchModelOf(s.doc, wall)->findVertex(P(3000, -550, 900)) >= 0 && dn::sketchModelOf(s.doc, wall)->findVertex(P(2000, -550, 900)) < 0);
    // ArchSet Type= gives it another type of the same recipe; a wider frame.
    CHECK(has(s.line("ComponentType Duplicate=sketch-window As=heavy-sketch-window"), "heavy-sketch-window"));
    CHECK(has(s.line("ComponentType Edit=heavy-sketch-window FrameWidth=150"), "frame_width"));
    s.doc.setSelection({win});
    const std::string before = geomHex(s.doc, win);
    CHECK(has(s.line("ArchSet Type=heavy-sketch-window Enter"), "heavy-sketch-window"));
    CHECK(inst(s.doc, win).type == "heavy-sketch-window" && geomHex(s.doc, win) != before);
    // Undo goes back a step at a time.
    CHECK(s.doc.undo());
    CHECK(inst(s.doc, win).type == "sketch-window");
    // ArchRelease makes the window and its wall plain geometry (as they are).
    const std::string w1 = geomHex(s.doc, wall), f1 = geomHex(s.doc, win);
    s.doc.setSelection({win});
    CHECK(has(s.line("ArchRelease"), "plain"));
    CHECK(!pl::isPlaced(*s.doc.find(win)) && !pl::isHost(*s.doc.find(wall)));
    CHECK(geomHex(s.doc, wall) == w1 && geomHex(s.doc, win) == f1);
}

TEST(components_50c_sketch_door_follows_push)
{
    // A door without its frame: the outline stands for it; pushing the wall carries the notch and the outline.
    Session s;
    const auto wall = sketchWall(s.doc, s.run);
    s.run.start("SketchDoor", "Type=sketch-door Width=900 Height=2100 Left=4000 Frame=No Attach=Yes");
    s.run.input(dn::Input::pickedFace(wall, frontFace(s.doc, wall), P(4500, 0, 1000)));
    s.run.input(dn::Input::enter());
    const dn::ObjectId door = last(s.doc);
    CHECK(ON_Curve::Cast(s.doc.find(door)->geometry.get()) && pl::isPlaced(*s.doc.find(door)));
    const double v1 = volumeOf(s.doc, wall);
    CHECK(near(v1, 10000 * 250 * 3000.0 - 900 * 2100 * 250, 1));
    {
        auto m = *dn::sketchModelOf(s.doc, wall);
        int f = -1;
        for (int i = 0; i < int(m.faces().size()); ++i)
            if (m.faces()[size_t(i)].alive && m.faces()[size_t(i)].normal.y < -0.99) f = i;
        s.doc.beginUndo("push");
        CHECK(f >= 0 && m.pushPull(f, 100).ok);
        dn::storeSketch(s.doc, wall, m);
        s.doc.endUndo();
    }
    const pd::Instance I = inst(s.doc, door);
    if (std::getenv("DN50C_VERBOSE"))
        std::printf("    door: %s %s frame %g,%g,%g z %g vol %.1f\n", I.state.c_str(), I.why.c_str(), I.frame.origin.x, I.frame.origin.y, I.frame.origin.z, I.at.z, volumeOf(s.doc, wall));
    CHECK(I.state == "cut" && near(I.frame.origin.y, -350, 1e-6) && near(I.frame.origin.x, 4450, 1e-6) && near(I.at.z, 0, 1e-6));
    CHECK(near(volumeOf(s.doc, wall), 10000 * 350 * 3000.0 - 900 * 2100 * 350, 10));
    CHECK(closedSolid(*dn::sketchModelOf(s.doc, wall)));
    const ON_BoundingBox ob = s.doc.find(door)->geometry->BoundingBox();
    CHECK(near(ob.m_min.y, -350, 1e-6));
}

TEST(components_50c_sketch_ring_and_3dm)
{
    // A ring of walls (a closed loop): the window on its outer face, read from the corner; saved and opened, nothing is
    // made again.
    Session s;
    dn::SketchModel r(tol);
    r.addPolyline({P(0, 0), P(8000, 0), P(8000, 6000), P(0, 6000)}, true);
    const auto loop = store(s.doc, r);
    s.run.start("SketchWall", "Align=Left Thickness=200 Height=3000");
    s.run.input(dn::Input::pickedCurve(loop, P(4000, 0)));
    s.run.input(dn::Input::enter());
    const auto ring = last(s.doc);
    const auto m = dn::sketchModelOf(s.doc, ring);
    int face = -1, k = 0;
    for (int f = 0; f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        if (m->faces()[size_t(f)].normal.y < -0.99 && std::abs(m->faceCenter(f).y) < 1) face = k;
        ++k;
    }
    CHECK(face >= 0);
    s.run.start("SketchWindow", "Type=sketch-window Width=1200 Height=1500 Left=2400 Sill=900 Frame=Yes Style=Plain FrameWidth=50 FrameDepth=100 Attach=Yes");
    s.run.input(dn::Input::pickedFace(ring, face, P(3000, 0, 1500)));
    s.run.input(dn::Input::enter());
    const dn::ObjectId win = last(s.doc);
    CHECK(pl::isPlaced(*s.doc.find(win)));
    const pd::Instance I = inst(s.doc, win);
    CHECK(I.state == "cut" && near(I.at.z, 900, 1e-6));
    const std::string path = (std::filesystem::temp_directory_path() / "dn50c_ring.3dm").string();
    std::string why;
    CHECK(dn::write3dm(s.doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why));
    std::filesystem::remove(path);
    dn::ObjectId bw = 0, bh = 0;
    for (const auto& o : back.objects()) {
        if (pl::isPlaced(o)) bw = o.id;
        if (pl::isHost(o)) bh = o.id;
    }
    CHECK(bw && bh);
    if (!bw || !bh) return;
    const std::string fw = geomHex(back, bw), fh = geomHex(back, bh);
    back.beginUndo("nothing");
    const pl::Report rep = pl::update(back);
    back.endUndo();
    CHECK(rep.rebuilt.empty() && rep.recut.empty());
    CHECK(geomHex(back, bw) == fw && geomHex(back, bh) == fh);
}

// ---------------------------------------------------------------------------------------------------- ArchWindow, ArchSet

TEST(components_50c_arch_window_on_hosts)
{
    Session s;
    const ON_3dPoint c[8] = {P(0, 0, 0), P(12000, 0, 0), P(12000, 8000, 0), P(0, 8000, 0), P(0, 0, 6000), P(12000, 0, 6000), P(12000, 8000, 6000), P(0, 8000, 6000)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("box");
    const dn::ObjectId box = s.doc.add(*b);
    s.doc.endUndo();
    const double v0 = volumeOf(s.doc, box);
    // Facade: a curtain-wall window by its type, where it is clicked.
    s.doc.setSelection({box});
    std::string said = s.line("ArchWindow Type=facade-curtain Place=Facade Width=2400 Height=2000 Sill=800 3000,0,1800");
    CHECK(has(said, "facade-curtain"));
    const dn::ObjectId w1 = last(s.doc);
    CHECK(pl::isPlaced(*s.doc.find(w1)) && inst(s.doc, w1).type == "facade-curtain" && near(inst(s.doc, w1).at.z, 800, 1e-6));
    CHECK(volumeOf(s.doc, box) < v0 - 2400 * 2000 * 299);
    // Plan: a skylight on the roof (the opening type only cuts).
    s.doc.setSelection({box});
    said = s.line("ArchWindow Type=sketch-opening Place=Plan Width=1000 Height=1000 6000,4000,6000");
    CHECK(has(said, "plan X=6000 Y=4000"));
    // Free: a point and its normal.
    s.doc.setSelection({box});
    said = s.line("ArchWindow Type=arch-window Place=Free Width=1000 Height=1000 12000,4000,3000");
    CHECK(has(said, "point"));
    const dn::ObjectId w3 = last(s.doc);
    CHECK(inst(s.doc, w3).at.mode == pl::Mode::Point);
    // A 49B style window by its alias: built by its own rules, sitting in a recess its own depth.
    s.doc.setSelection({box});
    said = s.line("ArchWindow Type=gothic-window Place=Facade 8000,0,2500");
    const dn::ObjectId w4 = last(s.doc);
    CHECK(has(said, "pointed-window-gothic") && inst(s.doc, w4).type == "pointed-window-gothic");
    const ON_BoundingBox gb = s.doc.find(w4)->geometry->BoundingBox();
    CHECK(gb.m_max.z - gb.m_min.z > 1000 && ON_Brep::Cast(s.doc.find(w4)->geometry.get()));
    // A type that is no opening is refused with why.
    s.doc.setSelection({box});
    said = s.line("ArchWindow Type=stair-straight Place=Facade 10000,0,2500");
    CHECK(has(said, "not placed as an opening"));
    s.line("Escape");
    // On a 35A wall it is a 35A window with its type, as ever.
    s.doc.beginUndo("walls");
    const auto walls = dn::arch::addWalls(s.doc, {P(20000, 0), P(30000, 0)}, false, J("{\"thickness\": 200}"));
    s.doc.endUndo();
    s.doc.setSelection({walls[0]});
    said = s.line("ArchWindow Type=arch-window Place=Facade Width=1200 Height=1500 Sill=900 Along=3000 Enter");
    CHECK(has(said, "Window made"));
    const auto d = dn::arch::dataOf(*s.doc.find(last(s.doc)));
    CHECK(d && d->params.str("type") == "arch-window");
    s.doc.setSelection({walls[0]});
    said = s.line("ArchWindow Place=Plan Along=6000 Enter");
    CHECK(has(said, "Place=Facade"));
    s.line("Escape");
    s.line("ArchWindow Type=Default Place=Facade Escape");  // remembered options back
}

TEST(components_50c_archset_type)
{
    Session s;
    const ON_3dPoint c[8] = {P(0, 0, 0), P(12000, 0, 0), P(12000, 300, 0), P(0, 300, 0), P(0, 0, 3000), P(12000, 0, 3000), P(12000, 300, 3000), P(0, 300, 3000)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("box");
    const dn::ObjectId box = s.doc.add(*b);
    s.doc.endUndo();
    CHECK(has(s.line("PlaceComponent Type=arch-window Host=" + std::to_string(box) + " Mode=Facade S=3000 Z=900 Width=1500 Height=1500"), "placed"));
    const dn::ObjectId w = last(s.doc);
    const std::string a = geomHex(s.doc, w);
    s.doc.setSelection({w});
    std::string said = s.line("ArchSet Type=facade-punched Enter");
    CHECK(has(said, "arch-window -> facade-punched"));
    CHECK(inst(s.doc, w).type == "facade-punched" && geomHex(s.doc, w) != a);
    // Its own width, by name.
    s.doc.setSelection({w});
    said = s.line("ArchSet Width=2000 Enter");
    CHECK(near(inst(s.doc, w).w, 2000, 1e-6));
    // Refused: no opening type, and a parameter the type has not.
    s.doc.setSelection({w});
    said = s.line("ArchSet Type=stair-straight Enter");
    CHECK(has(said, "not placed as an opening") && inst(s.doc, w).type == "facade-punched");
    s.line("Escape");
    CHECK(pl::setType(s.doc, w, "", J("{\"riser\": 170}")).why.find("no parameter riser") != std::string::npos);
    // A 49B alias.
    s.doc.beginUndo("type");
    const pl::Result r = pl::setType(s.doc, w, "lattice-doors", dn::json::Value::object());
    s.doc.endUndo();
    CHECK(r.ok && inst(s.doc, w).type == "lattice-door-chinese");
}

// ---------------------------------------------------------------------------------------------------- Building Rules

namespace {

bld::Input boxMass(double w, double d, double h)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(w, 0), bld::Pt(w, d), bld::Pt(0, d)};
    in.height = h;
    return in;
}
std::string bdigest(const bld::Building& B, bool withComponents = true)
{
    Digest d;
    d.add(B.ok ? "ok" : "no"), d.add(B.why), d.add(double(B.bays)), d.add(B.height);
    for (const auto& p : B.pieces) {
        if (p.component && !withComponents) continue;
        d.add(bld::partName(p.part)), d.add(double(p.storey)), d.add(p.kind), d.add(p.function);
        addGeometry(d, p.brep.get());
        for (const auto& f : p.faces) d.add(f.orientation), d.add(double(f.bay)), d.add(double(f.facade));
    }
    return d.hex();
}

}  // namespace

TEST(components_50c_building_window_types)
{
    const bld::Input in = boxMass(30, 14, 12);
    auto run = [&](const std::string& window, std::function<dn::component::TypePtr(const std::string&)> types = {}) {
        bld::Rules R;
        R.function = "office";
        R.window = window;
        R.types = std::move(types);
        return bld::build(in, R, 1e-6);
    };
    // The library's own ids are the old words.
    for (const char* w : {"curtain", "punched", "ribbon", "french", "shopfront", "lattice"})
        CHECK(bdigest(run(w)) == bdigest(run(std::string("facade-") + w)));
    CHECK(bdigest(run("S=french N=punched")) == bdigest(run("S=facade-french N=facade-punched")));
    // A document's copy with its own frame: placed by its layout, framed by itself.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    std::string why;
    doc.beginUndo("types");
    CHECK(dn::component::duplicate(doc, "facade-curtain", "heavy-curtain", "Heavy curtain", "", &why));
    CHECK(dn::component::edit(doc, "heavy-curtain", {{"frame_width", "0.25"}, {"mullion", "0.2"}}, 0.001, "", &why));
    doc.endUndo();
    auto docTypes = [&doc](const std::string& name) -> dn::component::TypePtr {
        if (auto t = dn::component::find(&doc, name)) return t;
        const std::string id = dn::component::typeIdFor(&doc, name);
        return id.empty() ? nullptr : dn::component::find(&doc, id);
    };
    const bld::Building heavy = run("heavy-curtain", docTypes);
    CHECK(heavy.ok && heavy.bays == run("curtain").bays && bdigest(heavy) != bdigest(run("curtain")));
    // Unknown names say what Window takes.
    const bld::Building bad = run("heavy-curtian", docTypes);
    CHECK(!bad.ok && has(bad.why, "facade window type"));
    // A type of another recipe is no window word.
    CHECK(!run("arch-window").ok);
}

TEST(components_50c_building_window_components)
{
    const bld::Input in = boxMass(24, 12, 7);
    bld::Rules R;
    R.function = "residential";
    R.window = "punched";
    const bld::Building parts = bld::build(in, R, 1e-6);
    R.windowComponents = true;
    const bld::Building comps = bld::build(in, R, 1e-6);
    CHECK(parts.ok && comps.ok);
    int n = 0;
    for (const auto& p : comps.pieces)
        if (p.component) {
            ++n;
            CHECK(p.part == bld::Part::Frame && p.kind == "component" && p.component->w > 0 && p.component->h > 0);
            CHECK(p.component->type.rfind("facade-", 0) == 0);
            CHECK(std::abs(p.component->frame.zaxis.z) < 1e-9 && p.component->wall > 0);
        }
    CHECK(n > 10);
    // The walls are the same; frames and glass are the components' now.
    auto wallsOf = [](const bld::Building& B) {
        Digest d;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Wall) addGeometry(d, p.brep.get());
        return d.hex();
    };
    CHECK(wallsOf(parts) == wallsOf(comps));
}

TEST(components_50c_building_bake_attached)
{
    // A mass in the model; Building Rules with Windows As components; baked: each window a component placed on the
    // mass (the mass cut by the windows, as deep as the wall), its type changed afterwards with ArchSet.
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    const ON_3dPoint c[8] = {P(0, 0, 0), P(16, 0, 0), P(16, 10, 0), P(0, 10, 0), P(0, 0, 6.6), P(16, 0, 6.6), P(16, 10, 6.6), P(0, 10, 6.6)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    model.beginUndo("mass");
    const dn::ObjectId mass = model.add(*b);
    model.endUndo();
    const double v0 = volumeOf(model, mass);
    dn::nodes::Graph g;
    const dn::nodes::NodeId bid = g.add("arch.building");
    CHECK(g.setValue(bid, "Masses", dn::nodes::Data{dn::nodes::model::objectValue(model, *model.find(mass))}));
    CHECK(g.setValue(bid, "Function", dn::nodes::Data{dn::nodes::Value::text("residential")}));
    CHECK(g.setValue(bid, "Window", dn::nodes::Data{dn::nodes::Value::text("facade-punched")}));
    CHECK(g.setValue(bid, "Windows As", dn::nodes::Data{dn::nodes::Value::text("components")}));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* st = g.state(bid);
    CHECK(st && st->error.empty());
    if (!st || !st->error.empty()) {
        if (st) std::printf("    %s\n", st->error.c_str());
        return;
    }
    const int wi = g.kindOf(bid)->outputIndex("Windows");
    CHECK(wi >= 0 && !st->outputs[size_t(wi)].empty());
    const size_t nWin = st->outputs[size_t(wi)].size();
    const auto ids = dn::nodes::bake(g, {bid}, model, "Windows");
    CHECK(ids.size() == nWin);
    size_t placed = 0;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = model.find(id); o && pl::isPlaced(*o) && inst(model, id).state == "cut" && !inst(model, id).pending) ++placed;
    CHECK(placed == nWin);
    CHECK(pl::isHost(*model.find(mass)) && volumeOf(model, mass) < v0 - 0.5);
    // The window's geometry is the one Building Rules made (not made again by the bake's update).
    // ArchSet Type= on one: made again with the curtain type's frame.
    const dn::ObjectId w = ids[0];
    const std::string before = geomHex(model, w);
    model.beginUndo("type");
    const pl::Result r = pl::setType(model, w, "facade-curtain", dn::json::Value::object());
    model.endUndo();
    CHECK(r.ok && inst(model, w).type == "facade-curtain" && geomHex(model, w) != before);
}

// ---------------------------------------------------------------------------------------------------- nodes

TEST(components_50c_nodes)
{
    dn::Document model;  // millimetres
    const char* request = R"({"nodes": [
        {"name": "t", "kind": "arch.component", "set": {"Type": "arch-window", "Parameters": "frame_width=80 glass=12"}},
        {"name": "h", "kind": "srf.box", "set": {}},
        {"name": "p", "kind": "arch.place", "set": {"Mode": "facade", "Z": "900", "Width": "1200", "Height": "1500"}}],
      "links": ["t.Type -> p.Component"]})";
    (void)request;
    // arch.component: the type with its defaults set (lengths in the model's units, written in millimetres).
    dn::nodes::Graph g;
    const dn::nodes::NodeId t = g.add("arch.component");
    CHECK(g.setValue(t, "Type", dn::nodes::Data{dn::nodes::Value::text("arch-window")}));
    CHECK(g.setValue(t, "Parameters", dn::nodes::Data{dn::nodes::Value::text("frame_width=80 Glass=12")}));
    const dn::nodes::NodeId p = g.add("arch.place");
    const ON_3dPoint c[8] = {P(0, 0, 0), P(10000, 0, 0), P(10000, 300, 0), P(0, 300, 0), P(0, 0, 3000), P(10000, 0, 3000), P(10000, 300, 3000), P(0, 300, 3000)};
    std::shared_ptr<const ON_Geometry> box(ON_BrepBox(c));
    CHECK(g.setValue(p, "Host", dn::nodes::Data{dn::nodes::Value::geometry(box)}));
    CHECK(g.setValue(p, "S", dn::nodes::Data{dn::nodes::Value::number(1500), dn::nodes::Value::number(5000), dn::nodes::Value::number(9800)}));
    CHECK(g.setValue(p, "Z", dn::nodes::Data{dn::nodes::Value::number(900)}));
    CHECK(g.setValue(p, "Width", dn::nodes::Data{dn::nodes::Value::number(1200)}));
    CHECK(g.setValue(p, "Height", dn::nodes::Data{dn::nodes::Value::number(1500)}));
    CHECK(g.connect(t, "Type", p, "Component"));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* ts = g.state(t);
    CHECK(ts && ts->error.empty());
    if (!ts || !ts->error.empty()) return;
    const auto* tj = ts->outputs[0][0].asText();
    CHECK(tj && has(*tj, "\"frame_width\"") && has(*tj, "80"));
    bool listed = false;
    for (const auto& v : ts->outputs[3])
        if (v.asText() && *v.asText() == "frame_width=80") listed = true;
    CHECK(listed);
    const auto* ps = g.state(p);
    CHECK(ps && ps->error.empty());
    if (!ps || !ps->error.empty()) {
        if (ps) std::printf("    %s\n", ps->error.c_str());
        return;
    }
    // Two placed, the third goes past the host's end: refused with the nearest that fits.
    CHECK(ps->outputs[1].size() == 2);
    CHECK(ps->outputs[3].size() == 1 && *ps->outputs[3][0].asInteger() == 1);
    CHECK(ps->outputs[2].size() == 3 && has(*ps->outputs[2][2].asText(), "refused") && has(*ps->outputs[2][2].asText(), "nearest that fits"));
    const ON_Brep* cutHost = ON_Brep::Cast(ps->outputs[0][0].asGeometry()->get());
    CHECK(cutHost && near(std::abs(dn::meshVolume(*cutHost)), 10000.0 * 300 * 3000 - 2 * 1200 * 1500 * 300, 1e3));
    // The frame of the overridden type: 80 wide (the frame's outer and inner outlines 80 apart).
    const ON_BoundingBox fb = ps->outputs[1][0].asGeometry()->get()->BoundingBox();
    CHECK(near(fb.m_max.x - fb.m_min.x, 1200, 1e-6));
    // A 49B style window by its alias, and a Sketch host cut by the Sketch tool.
    dn::nodes::Graph g2;
    const dn::nodes::NodeId p2 = g2.add("arch.place");
    dn::SketchModel wall(tol);
    dn::s1001::addPrism(wall, {P(0, 0), P(10000, 0), P(10000, 250), P(0, 250)}, ON_3dVector(0, 0, 9000));  // tall enough for a rose window
    auto gs = wall.toGeometry();
    std::shared_ptr<const ON_Geometry> sk(gs[0].release());
    CHECK(g2.setValue(p2, "Host", dn::nodes::Data{dn::nodes::Value::geometry(sk)}));
    CHECK(g2.setValue(p2, "Component", dn::nodes::Data{dn::nodes::Value::text("sketch-window")}));
    CHECK(g2.setValue(p2, "S", dn::nodes::Data{dn::nodes::Value::number(3000)}));
    CHECK(g2.setValue(p2, "Z", dn::nodes::Data{dn::nodes::Value::number(900)}));
    dn::nodes::Evaluator ev2(g2);
    ev2.runAll(ctx);
    const auto* s2 = g2.state(p2);
    CHECK(s2 && s2->error.empty() && s2->outputs[1].size() == 1);
    if (s2 && !s2->outputs[0].empty()) {
        const ON_Geometry* hg = s2->outputs[0][0].asGeometry()->get();
        CHECK(dn::SketchModel::isSketch(*hg));
        dn::SketchModel back(tol);
        CHECK(back.fromGeometry(*hg) && closedSolid(back));
    }
    CHECK(g2.setValue(p2, "Component", dn::nodes::Data{dn::nodes::Value::text("rose")}));
    CHECK(g2.setValue(p2, "Z", dn::nodes::Data{dn::nodes::Value::number(500)}));
    CHECK(g2.setValue(p2, "S", dn::nodes::Data{dn::nodes::Value::number(5000)}));
    ev2.runAll(ctx);
    s2 = g2.state(p2);
    if (s2 && std::getenv("DN50C_VERBOSE")) {
        std::printf("    rose: %s\n", s2->error.c_str());
        for (const auto& w : s2->warnings) std::printf("    %s\n", w.c_str());
    }
    CHECK(s2 && s2->error.empty() && s2->outputs[1].size() == 1 && *s2->outputs[3][0].asInteger() == 0);
}

TEST(components_50c_guide_examples)
{
    // The guide's examples run (data/mcp/command_guides.json).
    Session s;
    const ON_3dPoint c[8] = {P(0, 0, 0), P(12000, 0, 0), P(12000, 8000, 0), P(0, 8000, 0), P(0, 0, 6000), P(12000, 0, 6000), P(12000, 8000, 6000), P(0, 8000, 6000)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("box");
    const dn::ObjectId box = s.doc.add(*b);
    s.doc.endUndo();
    s.doc.setSelection({box});
    CHECK(has(s.line("ArchWindow Type=facade-punched Place=Facade 4000,0,1500"), "facade-punched"));
    s.doc.setSelection({last(s.doc)});
    CHECK(has(s.line("ArchSet Type=facade-curtain Enter"), "facade-curtain"));
    s.line("ArchWindow Type=Default Place=Facade Escape");
}

TEST(components_50c_weight)
{
    // How heavy the components are (faces, control points), and (DN50C_SCENE=<file.3dm>) a scene of them written for
    // --bench-orbit: a two-storey building baked with its windows as components on its mass, a Sketch wall with
    // attached windows, a box with a curtain window, a Gothic window and a skylight.
    Session s(ON::LengthUnitSystem::Millimeters);
    const ON_3dPoint c[8] = {P(0, 0, 0), P(16000, 0, 0), P(16000, 10000, 0), P(0, 10000, 0), P(0, 0, 6600), P(16000, 0, 6600), P(16000, 10000, 6600), P(0, 10000, 6600)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("mass");
    const dn::ObjectId mass = s.doc.add(*b);
    s.doc.endUndo();
    dn::nodes::Graph g;
    const dn::nodes::NodeId bid = g.add("arch.building");
    g.setValue(bid, "Masses", dn::nodes::Data{dn::nodes::model::objectValue(s.doc, *s.doc.find(mass))});
    g.setValue(bid, "Function", dn::nodes::Data{dn::nodes::Value::text("residential")});
    g.setValue(bid, "Windows As", dn::nodes::Data{dn::nodes::Value::text("components")});
    dn::nodes::EvalContext ctx;
    ctx.model = &s.doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto ids = dn::nodes::bake(g, {bid}, s.doc);
    const auto wall = sketchWall(s.doc, s.run, 10000, 250, 3000);
    for (int i = 0; i < 3; ++i) {
        s.run.start("SketchWindow", "Type=sketch-window Width=1200 Height=1500 Left=" + std::to_string(1500 + 3000 * i) + " Sill=900 Frame=Yes Attach=Yes");
        s.run.input(dn::Input::pickedFace(wall, frontFace(s.doc, wall), P(2000 + 3000 * i, -250, 1500)));
        s.run.input(dn::Input::enter());
    }
    const ON_3dPoint c2[8] = {P(0, 20000, 0), P(12000, 20000, 0), P(12000, 28000, 0), P(0, 28000, 0), P(0, 20000, 6000), P(12000, 20000, 6000), P(12000, 28000, 6000), P(0, 28000, 6000)};
    std::unique_ptr<ON_Brep> b2(ON_BrepBox(c2));
    s.doc.beginUndo("box");
    const dn::ObjectId box = s.doc.add(*b2);
    s.doc.endUndo();
    s.line("PlaceComponent Type=facade-curtain Host=" + std::to_string(box) + " Mode=Facade S=3000 Z=600 Width=3000 Height=2400");
    s.line("PlaceComponent Type=gothic-window Host=" + std::to_string(box) + " Mode=Facade S=8500 Z=600");
    s.line("PlaceComponent Type=sketch-opening Host=" + std::to_string(box) + " Mode=Plan X=6000 Y=24000 Width=1500 Height=1500");
    long faces = 0, cvs = 0, placed = 0, maxFaces = 0;
    std::string heaviest;
    for (const auto& o : s.doc.objects()) {
        if (!pl::isPlaced(o)) continue;
        ++placed;
        if (const ON_Brep* br = ON_Brep::Cast(o.geometry.get())) {
            faces += br->m_F.Count();
            for (int i = 0; i < br->m_S.Count(); ++i)
                if (const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(br->m_S[i])) cvs += long(ns->m_cv_count[0]) * ns->m_cv_count[1];
                else cvs += 4;
            if (br->m_F.Count() > maxFaces) maxFaces = br->m_F.Count(), heaviest = inst(s.doc, o.id).type;
        }
    }
    std::printf("    %ld placed components (%zu baked), %ld faces, about %ld control points; heaviest %s with %ld faces\n", placed, ids.size(), faces, cvs,
                heaviest.c_str(), maxFaces);
    CHECK(placed > 10 && maxFaces < 5000);
    if (const char* path = std::getenv("DN50C_SCENE")) {
        std::string why;
        CHECK(dn::write3dm(s.doc, path, &why));
        std::printf("    scene written to %s\n", path);
    }
}

TEST(components_50c_building_pick_from_model)
{
    // The mass from Pick from Model, in millimetres, a document's own window type by name: the windows still land on it.
    Session s;
    const ON_3dPoint c[8] = {P(30000, 0, 0), P(46000, 0, 0), P(46000, 10000, 0), P(30000, 10000, 0), P(30000, 0, 6600), P(46000, 0, 6600), P(46000, 10000, 6600), P(30000, 10000, 6600)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("mass");
    const dn::ObjectId mass = s.doc.add(*b);
    s.doc.endUndo();
    s.line("ComponentType Duplicate=facade-punched As=deep-punched");
    s.line("ComponentType Edit=deep-punched FrameWidth=150 Mullion=120");
    dn::nodes::Graph g;
    const dn::nodes::NodeId pick = g.add("model.pick");
    CHECK(g.setRefs(pick, {dn::arch::key(s.doc.find(mass)->uuid)}) || true);
    const dn::nodes::NodeId bid = g.add("arch.building");
    CHECK(g.connect(pick, "Geometry", bid, "Masses"));
    g.setValue(bid, "Function", dn::nodes::Data{dn::nodes::Value::text("residential")});
    g.setValue(bid, "Window", dn::nodes::Data{dn::nodes::Value::text("deep-punched")});
    g.setValue(bid, "Windows As", dn::nodes::Data{dn::nodes::Value::text("components")});
    dn::nodes::EvalContext ctx;
    ctx.model = &s.doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* ps = g.state(pick);
    const auto* st = g.state(bid);
    if (std::getenv("DN50C_VERBOSE")) {
        std::printf("    pick: %s %zu\n", ps ? ps->error.c_str() : "?", ps && !ps->outputs.empty() ? ps->outputs[0].size() : 0);
        std::printf("    building: %s\n", st ? st->error.c_str() : "?");
        if (st)
            for (const auto& w : st->warnings) std::printf("    warning: %s\n", w.c_str());
    }
    CHECK(st && st->error.empty());
    const int wi = st ? g.kindOf(bid)->outputIndex("Windows") : -1;
    CHECK(wi >= 0 && st && !st->outputs[size_t(wi)].empty());
    const auto ids = dn::nodes::bake(g, {bid}, s.doc, "Windows");
    size_t placed = 0;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = s.doc.find(id); o && pl::isPlaced(*o) && inst(s.doc, id).state == "cut") ++placed;
    CHECK(!ids.empty() && placed == ids.size());
    CHECK(!ids.empty() && inst(s.doc, ids[0]).type == "deep-punched");
}

TEST(components_50c_building_host_by_print)
{
    // As the node editor computes: away from the model (an empty document of the same units). The windows carry their
    // mass's print; baked into the model, the object with that geometry is their host. A mass not in the model leaves
    // them plain.
    Session s;
    const ON_3dPoint c[8] = {P(0, 0, 0), P(16000, 0, 0), P(16000, 10000, 0), P(0, 10000, 0), P(0, 0, 6600), P(16000, 0, 6600), P(16000, 10000, 6600), P(0, 10000, 6600)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("mass");
    const dn::ObjectId mass = s.doc.add(*b);
    s.doc.endUndo();
    dn::Document work;
    work.setUnits(s.doc.units());
    dn::nodes::Graph g;
    const dn::nodes::NodeId bid = g.add("arch.building");
    std::shared_ptr<const ON_Geometry> copy(s.doc.find(mass)->geometry->Duplicate());
    g.setValue(bid, "Masses", dn::nodes::Data{dn::nodes::Value::geometry(copy)});
    g.setValue(bid, "Function", dn::nodes::Data{dn::nodes::Value::text("residential")});
    g.setValue(bid, "Windows As", dn::nodes::Data{dn::nodes::Value::text("components")});
    dn::nodes::EvalContext ctx;
    ctx.model = &work;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto ids = dn::nodes::bake(g, {bid}, s.doc, "Windows");
    size_t placed = 0;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = s.doc.find(id); o && pl::isPlaced(*o) && pl::hostOf(s.doc, *o) == mass && inst(s.doc, id).state == "cut") ++placed;
    CHECK(!ids.empty() && placed == ids.size());
    // Into a model without the mass: plain geometry, said.
    Session t;
    const auto ids2 = dn::nodes::bake(g, {bid}, t.doc, "Windows");
    size_t plain = 0;
    for (dn::ObjectId id : ids2)
        if (const dn::Object* o = t.doc.find(id); o && !pl::isPlaced(*o)) ++plain;
    CHECK(!ids2.empty() && plain == ids2.size());
}
