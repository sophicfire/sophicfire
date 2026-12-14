// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50B (docs/commands/batch50_components.md "50B", docs/commands/components.md section 7): components placed by real
// lengths. Facade coordinates (s along the section at the component's height, z above a level or the host's base; on a
// 35A wall s is its `along`), plan coordinates (straight down onto a roof), free points (re-landed on the nearest point),
// openings cut as prisms along the normal (across a polysurface's edges too), refusals with the nearest that fits, hosts
// changing (cut again, components re-measured) and deleted (components go too), one undo step per action.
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
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementModel.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace {

namespace pl = dn::place;
namespace pd = dn::place::detail;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t = 1e-6) { return std::abs(a - b) <= t; }

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}

// ---- geometry digests (vertices and edge ends, 17 digits)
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
};
std::uint64_t geomDigest(const ON_Geometry* g)
{
    Digest d;
    if (const ON_Brep* b = ON_Brep::Cast(g)) {
        d.add(double(b->m_V.Count())), d.add(double(b->m_F.Count()));
        for (int i = 0; i < b->m_V.Count(); ++i) d.add(b->m_V[i].point);
    } else if (g) {
        const ON_BoundingBox box = g->BoundingBox();
        d.add(box.m_min), d.add(box.m_max);
    }
    return d.h;
}
std::uint64_t docDigest(const dn::Document& doc)
{
    Digest d;
    for (const auto& o : doc.objects()) {
        d.add(double(geomDigest(o.geometry.get())));
        if (auto a = dn::arch::dataOf(o)) d.add(dn::json::write(a->params));
    }
    return d.h;
}

// ---- a session playing typed lines as run_command does
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });  // what the step's end says
        // PlaceComponent's remembered options as they start (another test may have changed them).
        player.play(dn::commandFileLines("PlaceComponent Type=arch-window Mode=Facade From=Corner Panel=Flat Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    // Plays a line; what was said while it ran.
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN50B_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId lastId() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
};

// A closed box from (x0, y0, z0) to (x1, y1, z1).
dn::ObjectId addBox(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1, const char* name = nullptr)
{
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    const dn::ObjectId id = doc.add(*b);
    if (name) {
        dn::Object o = *doc.find(id);
        (void)o;
    }
    return id;
}

// A curved wall: the ring between radius r and r + t, from angle a0 to a1 (degrees), height h, as an extrusion.
std::unique_ptr<ON_Extrusion> curvedWall(double r, double t, double a0, double a1, double h)
{
    const double A0 = a0 * ON_PI / 180, A1 = a1 * ON_PI / 180;
    ON_Arc outer(ON_Circle(ON_xy_plane, r + t), ON_Interval(A0, A1));
    ON_Arc inner(ON_Circle(ON_xy_plane, r), ON_Interval(A0, A1));
    auto* pc = new ON_PolyCurve;
    pc->Append(new ON_ArcCurve(outer));
    pc->Append(new ON_LineCurve(outer.EndPoint(), inner.EndPoint()));
    ON_ArcCurve* in = new ON_ArcCurve(inner);
    in->Reverse();
    pc->Append(in);
    pc->Append(new ON_LineCurve(inner.StartPoint(), outer.StartPoint()));
    std::unique_ptr<ON_PolyCurve> holder(pc);
    std::unique_ptr<ON_Extrusion> e(ON_Extrusion::CreateFrom3dCurve(*pc, &ON_xy_plane, h, true));
    return e;
}

// A prism from a plan polygon (counterclockwise), `h` high.
std::unique_ptr<ON_Brep> prism(const std::vector<ON_3dPoint>& plan, double h)
{
    dn::SketchModel sm(0.001);
    dn::s1001::addPrism(sm, plan, ON_3dVector(0, 0, h));
    return sm.toBrep();
}

const pd::Instance inst(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? pd::instanceOf(*o->geometry).value_or(pd::Instance()) : pd::Instance();
}
std::string state(const dn::Document& doc, dn::ObjectId id) { return inst(doc, id).state; }
bool cut(const dn::Document& doc, dn::ObjectId host) { return doc.find(host) && pl::isHost(*doc.find(host)); }

// Whether a ray along -n from outside at p passes the host's front (meets it more than `depth` in).
bool openAt(const dn::Document& doc, dn::ObjectId host, const ON_3dPoint& p, const ON_3dVector& n, double depth)
{
    pd::HostView v(doc, *doc.find(host)->geometry);
    double t = 0;
    ON_3dVector hn;
    if (!v.ray(p + 1000 * n, -n, t, hn)) return true;
    return t > 1000 + depth;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------- 35A walls

TEST(placement_50b_wall_s_is_along)
{
    // A 35A house; a window placed by facade coordinates is the same window as one placed by along and sill.
    auto house = [](dn::Document& doc) {
        doc.beginUndo("setup");
        dn::arch::addLevels(doc, 2, 0, 3000);
        const auto walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
        doc.endUndo();
        return walls;
    };
    Session a;
    const auto wa = house(a.doc);
    const std::string said = a.line("PlaceComponent Type=arch-window Host=" + std::to_string(wa[0]) + " Mode=Facade S=3000 Z=900 Width=1200 Height=1500");
    CHECK(has(said, "placed in"));
    const dn::ObjectId win = a.lastId();
    const auto d = dn::arch::dataOf(*a.doc.find(win));
    CHECK(d && near(d->params.num("along"), 3000) && near(d->params.num("sill"), 900));
    const dn::Info info = pl::details(a.doc, *a.doc.find(win));
    CHECK(info.get("s") && near(info.get("s")->number, 3000) && info.get("z") && near(info.get("z")->number, 900));
    CHECK(info.get("mode")->text == "facade" && info.get("from")->text == "corner" && info.get("state")->text == "cut");
    dn::Document b;
    const auto wb = house(b);
    b.beginUndo("old");
    dn::arch::addOpening(b, dn::arch::Kind::Window, wb[0], J("{\"along\": 3000, \"sill\": 900, \"width\": 1200, \"height\": 1500, \"type\": \"arch-window\"}"), std::nullopt);
    b.endUndo();
    CHECK(geomDigest(a.doc.find(win)->geometry.get()) == geomDigest(b.objects().back().geometry.get()));
    CHECK(geomDigest(a.doc.find(wa[0])->geometry.get()) == geomDigest(b.find(wb[0])->geometry.get()));
    // MoveComponent S= on it is ArchSet along.
    a.doc.setSelection({win});
    CHECK(has(a.line("MoveComponent S=4500"), "moved"));
    CHECK(near(dn::arch::dataOf(*a.doc.find(win))->params.num("along"), 4500));
    // Refused past its wall's end, with the nearest that fits.
    a.doc.setSelection({win});
    const std::string r = a.line("MoveComponent S=9800");
    CHECK(has(r, "refused") && has(r, "past the wall's end") && has(r, "Nearest that fits: S=9100"));
    if (!has(r, "S=9100")) std::printf("%s\n", r.c_str());
    CHECK(near(dn::arch::dataOf(*a.doc.find(win))->params.num("along"), 4500));
    // Refused over another opening.
    const std::string o = a.line("PlaceComponent Type=arch-window Host=" + std::to_string(wa[0]) + " S=5000 Z=900");
    CHECK(has(o, "refused") && has(o, "overlaps"));
}

TEST(placement_50b_old_35a_files_read_the_same)
{
    // An old house (no types, no placement data): reading its placements, the step's update and a 3dm round trip change
    // nothing.
    dn::Document doc;
    doc.beginUndo("setup");
    dn::arch::addLevels(doc, 2, 0, 3000);
    const auto walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
    dn::arch::addOpening(doc, dn::arch::Kind::Door, walls[0], J("{\"along\": 2000}"), std::nullopt);
    dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[1], J("{}"), P(10000, 3000, 0));
    dn::arch::addOpening(doc, dn::arch::Kind::Window, walls[2], J("{\"along\": 5000, \"width\": 150, \"height\": 600, \"sill\": 1500}"), std::nullopt);
    doc.endUndo();
    const auto before = docDigest(doc);
    const std::string list = pl::listText(doc);
    CHECK(has(list, "S=2000 Z=0") && has(list, "S=3000 Z=900") && has(list, "S=5000 Z=1500"));
    doc.beginUndo("touch");
    const pl::Report r = pl::update(doc);
    doc.endUndo();
    CHECK(r.rebuilt.empty() && r.recut.empty() && docDigest(doc) == before);
    const std::string path = (std::filesystem::temp_directory_path() / "dn_placement_50b_old.3dm").string();
    std::string why;
    CHECK(dn::write3dm(doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why));
    std::filesystem::remove(path);
    CHECK(docDigest(back) == before);
    CHECK(pl::listText(back) == list);
}

TEST(placement_50b_wall_axis)
{
    // A window measured from a grid axis follows the axis.
    Session s;
    s.doc.beginUndo("setup");
    dn::arch::addLevels(s.doc, 1, 0, 3000);
    const auto walls = dn::arch::addWalls(s.doc, {P(0, 0), P(10000, 0)}, false, J("{\"thickness\": 200}"));
    const dn::ObjectId grid = dn::arch::create(s.doc, dn::arch::Kind::Grid, J("{}"), {P(4000, -2000), P(4000, 2000)});
    s.doc.endUndo();
    const std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(walls[0]) + " From=Axis Axis=" + std::to_string(grid) + " S=500 Z=900");
    CHECK(has(said, "placed in"));
    const dn::ObjectId win = s.lastId();
    CHECK(near(dn::arch::dataOf(*s.doc.find(win))->params.num("along"), 4500));
    // The axis moves 1000 along the wall: the window goes with it.
    s.doc.beginUndo("move grid");
    std::unique_ptr<ON_Geometry> g(s.doc.find(grid)->geometry->Duplicate());
    g->Transform(ON_Xform::TranslationTransformation(1000, 0, 0));
    s.doc.replace(grid, *g);
    s.doc.endUndo();
    CHECK(near(dn::arch::dataOf(*s.doc.find(win))->params.num("along"), 5500));
    const dn::Info info = pl::details(s.doc, *s.doc.find(win));
    CHECK(info.get("from")->text == "axis" && near(info.get("s")->number, 500));
    // Back to the PlaceComponent run's remembered From=Corner for the next tests.
    s.line("PlaceComponent From=Corner Escape");
}

// ---------------------------------------------------------------------------------------------------- curved facade

TEST(placement_50b_curved_facade)
{
    Session s;
    std::unique_ptr<ON_Extrusion> e = curvedWall(10000, 300, -20, 20, 9000);
    CHECK(e != nullptr);
    if (!e) return;
    s.doc.beginUndo("host");
    const dn::ObjectId host = s.doc.add(*e);
    s.doc.endUndo();
    // Corner 1: the outer arc's start (corner 0 is the inner one nearest the south-west). Follow: the window bends.
    std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " Mode=Facade Corner=1 S=1200 Z=3900 Width=1400 Height=1600 Panel=Follow");
    CHECK(has(said, "placed on"));
    const dn::ObjectId win = s.lastId();
    CHECK(state(s.doc, win) == "cut" && cut(s.doc, host));
    // Its width along the curve is exactly 1400, its middle 1200 + 700... measured on the arc: the middle is at s = 1200.
    auto check = [&](double R) {
        pd::HostView v(s.doc, *pl::formOf(*s.doc.find(host)));
        const pd::Instance I = inst(s.doc, win);
        const pd::Landing l = pd::land(s.doc, v, I.at, 1400, 1600);
        CHECK(l.ok && l.strip.size() >= 2);
        if (!l.ok || l.strip.size() < 2) return;
        auto angle = [](const ON_3dPoint& p) { return std::atan2(p.y, p.x); };
        const double arc = (angle(l.strip.back()) - angle(l.strip.front())) * R;
        CHECK(near(arc, 1400, 0.05));
        // The middle, along the outer arc from its start (-20 degrees).
        const ON_3dPoint mid = l.frame.origin;
        const double sMid = (angle(mid) + 20 * ON_PI / 180) * R;
        CHECK(near(sMid, 1200, 0.05));
        CHECK(near(mid.z, 3900, 1e-6));
        if (!near(arc, 1400, 0.05) || !near(sMid, 1200, 0.05)) std::printf("  arc %.4f middle %.4f\n", arc, sMid);
    };
    check(10300);
    {
        // The bent window lies in its opening: just behind the facade, round its middle.
        const pd::Instance I = inst(s.doc, win);
        const ON_BoundingBox bb = s.doc.find(win)->geometry->BoundingBox();
        const ON_3dPoint mid = I.frame.origin + 800 * I.frame.yaxis;
        if (std::getenv("DN50B_VERBOSE"))
            std::printf("follow box %g %g %g - %g %g %g, middle %g %g %g\n", bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z, mid.x, mid.y, mid.z);
        CHECK(bb.IsPointIn(mid - 150 * I.frame.zaxis) && near(bb.m_max.z - bb.m_min.z, 1600, 1e-3));
        const ON_Brep* b = ON_Brep::Cast(s.doc.find(win)->geometry.get());
        CHECK(b && b->IsValid() && b->m_F.Count() > 20);
        if (b && std::getenv("DN50B_VERBOSE")) {
            const dn::DisplayMesh dm = dn::meshBrep(*b, dn::displaySettings(*b));
            ON_3dVector out(0, 0, 0);
            for (const auto& n : dm.normals) out = out + n;
            std::printf("follow mesh: %zu faces, %zu points, normals sum %g %g %g, solid %d orient %d\n", dm.faces.size(), dm.vertices.size(), out.x, out.y, out.z,
                        b->IsSolid() ? 1 : 0, b->SolidOrientation());        }
    }
    // A flat one beside it: its own width is 1400 (a chord), its middle at s = 3200.
    said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " Corner=1 S=3200 Z=3900 Width=1400 Height=1600 Panel=Flat");
    CHECK(has(said, "placed on"));
    const dn::ObjectId flatWin = s.lastId();
    {
        const pd::Instance I = inst(s.doc, flatWin);
        CHECK(near(I.u1 - I.u0, 1400, 1e-6) && I.state == "cut");
    }
    // The opening is cut through: a ray at the window's middle goes through the wall.
    {
        const pd::Instance I = inst(s.doc, win);
        CHECK(openAt(s.doc, host, I.frame.origin + 800 * I.frame.yaxis, I.frame.zaxis, 400));
    }
    // The form changes (its history made it again: a new geometry): radius 12000. The windows are measured again and
    // stay at s = 1200 and 3200 from the outer arc's start, z = 3900.
    const auto beforeHost = s.doc.find(host)->geometry;
    std::unique_ptr<ON_Extrusion> e2 = curvedWall(12000, 300, -20, 20, 9000);
    s.doc.beginUndo("form");
    s.doc.replace(host, *e2);
    s.doc.endUndo();
    CHECK(s.doc.find(host)->geometry != beforeHost && cut(s.doc, host));
    CHECK(near(inst(s.doc, win).at.s, 1200) && near(inst(s.doc, win).at.z, 3900) && state(s.doc, win) == "cut");
    check(12300);
    {
        const pd::Instance I = inst(s.doc, flatWin);
        const double sMid = (std::atan2(I.frame.origin.y, I.frame.origin.x) + 20 * ON_PI / 180) * 12300;
        CHECK(near(sMid, 3200, 0.05) && I.state == "cut");
        CHECK(openAt(s.doc, host, I.frame.origin + 800 * I.frame.yaxis, I.frame.zaxis, 400));
    }
    // Undo puts the old form and its windows back.
    CHECK(s.doc.undo());
    CHECK(s.doc.find(host)->geometry == beforeHost);
}

TEST(placement_50b_pieces)
{
    // Two towers in one host: the section at a height has two pieces; the one asked for is used, and a piece that goes
    // is reported (the window is not moved onto the other).
    Session s;
    std::unique_ptr<ON_Brep> b = prism({P(0, 0), P(6000, 0), P(6000, 6000), P(0, 6000)}, 20000);
    std::unique_ptr<ON_Brep> b2 = prism({P(12000, 0), P(18000, 0), P(18000, 6000), P(12000, 6000)}, 20000);
    b->Append(*b2);
    s.doc.beginUndo("host");
    const dn::ObjectId host = s.doc.add(*b);
    s.doc.endUndo();
    // Clicked at the right tower's south face: piece 1.
    std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " Mode=Facade Z=900 At=15000,0,1500");
    CHECK(has(said, "piece 1 of 2"));
    const dn::ObjectId win = s.lastId();
    CHECK(inst(s.doc, win).at.piece == 1 && near(inst(s.doc, win).at.s, 3000) && state(s.doc, win) == "cut");
    CHECK(near(inst(s.doc, win).frame.origin.x, 15000, 1e-6));
    // S= on piece 0 goes to the left tower.
    said = s.line("PlaceComponent Host=" + std::to_string(host) + " Piece=0 S=3000 Z=900");
    CHECK(has(said, "piece 0 of 2"));
    CHECK(near(inst(s.doc, s.lastId()).frame.origin.x, 3000, 1e-6));
    // The right tower is taken away: its window's piece is gone.
    std::unique_ptr<ON_Brep> one = prism({P(0, 0), P(6000, 0), P(6000, 6000), P(0, 6000)}, 20000);
    s.doc.beginUndo("form");
    s.doc.replace(host, *one);
    s.doc.endUndo();
    CHECK(state(s.doc, win) == "lost" && has(inst(s.doc, win).why, "piece 1") && has(inst(s.doc, win).why, "1 piece"));
    bool said2 = false;
    for (const auto& m : s.said) said2 = said2 || (has(m, "is lost") && has(m, "piece 1"));
    CHECK(said2);
    CHECK(near(inst(s.doc, win).frame.origin.x, 15000, 1e-6));  // not moved
    const dn::Info info = pl::details(s.doc, *s.doc.find(win));
    CHECK(info.get("state")->text == "lost" && info.get("why"));
}

// ---------------------------------------------------------------------------------------------------- plan and point

TEST(placement_50b_plan_skylight)
{
    // A gable house 10 m long (x), 8 m deep (y), eaves 3 m, ridge 5 m along x at y = 4000. A skylight in plan.
    Session s;
    std::vector<ON_3dPoint> sect{P(0, 0, 0), P(0, 8000, 0), P(0, 8000, 3000), P(0, 4000, 5000), P(0, 0, 3000)};
    dn::SketchModel sm(0.001);
    dn::s1001::addPrism(sm, sect, ON_3dVector(10000, 0, 0));
    std::unique_ptr<ON_Brep> b = sm.toBrep();
    s.doc.beginUndo("host");
    const dn::ObjectId host = s.doc.add(*b);
    s.doc.endUndo();
    std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " Mode=Plan X=5000 Y=2000 Width=800 Height=1000");
    CHECK(has(said, "plan X=5000 Y=2000"));
    const dn::ObjectId sky = s.lastId();
    const pd::Instance I = inst(s.doc, sky);
    CHECK(I.state == "cut");
    // On the south slope: its middle at z = 3000 + 2000 / 2; its normal leans 26.57 degrees south.
    const ON_3dPoint mid = I.frame.origin + 500 * I.frame.yaxis;
    CHECK(near(mid.x, 5000, 1e-6) && near(mid.y, 2000, 1e-3) && near(mid.z, 4000, 1e-3));
    CHECK(near(std::atan2(-I.frame.zaxis.y, I.frame.zaxis.z) * 180 / ON_PI, std::atan(0.5) * 180 / ON_PI, 1e-3));
    // Too near the ridge: refused, with the nearest that fits.
    said = s.line("PlaceComponent Host=" + std::to_string(host) + " Mode=Plan X=2000 Y=3700 Width=800 Height=1000");
    CHECK(has(said, "refused") && has(said, "corner") && has(said, "Nearest that fits: X=2000 Y="));
    // Back to facade for the next tests (Mode is remembered).
    s.line("PlaceComponent Mode=Facade Escape");
}

TEST(placement_50b_free_point)
{
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " Mode=Point At=4000,-50,3000 Width=1000 Height=1200");
    CHECK(has(said, "placed on"));
    const dn::ObjectId w = s.lastId();
    pd::Instance I = inst(s.doc, w);
    CHECK(I.state == "cut" && near(I.at.point.y, 0, 1e-6) && near(I.at.normal.y, -1, 1e-6));
    // The face moves out 100: the window lands on the nearest point again.
    s.doc.beginUndo("form");
    {
        const ON_3dPoint c[8] = {P(0, -100, 0), P(10000, -100, 0), P(10000, 300, 0), P(0, 300, 0), P(0, -100, 6000), P(10000, -100, 6000), P(10000, 300, 6000), P(0, 300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.replace(host, *b);
    }
    s.doc.endUndo();
    I = inst(s.doc, w);
    CHECK(I.state == "cut" && near(I.frame.origin.y, -100, 1e-6) && near(I.frame.origin.x, 4000, 1e-6));
    // The face goes 2 m back: too far to land; reported, not moved.
    s.doc.beginUndo("form");
    {
        const ON_3dPoint c[8] = {P(0, 2000, 0), P(10000, 2000, 0), P(10000, 2300, 0), P(0, 2300, 0), P(0, 2000, 6000), P(10000, 2000, 6000), P(10000, 2300, 6000), P(0, 2300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.replace(host, *b);
    }
    s.doc.endUndo();
    I = inst(s.doc, w);
    CHECK(I.state == "lost" && has(I.why, "nearest point is now") && near(I.frame.origin.y, -100, 1e-6));
    // Turned 40 degrees about its point: the normal turned too much.
    s.doc.beginUndo("form");
    {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(10000, 0, 0), P(10000, 300, 0), P(0, 300, 0), P(0, 0, 6000), P(10000, 0, 6000), P(10000, 300, 6000), P(0, 300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        ON_Xform rot;
        rot.Rotation(40 * ON_PI / 180, ON_3dVector::ZAxis, P(4000, 0, 0));
        b->Transform(rot);
        s.doc.replace(host, *b);
    }
    s.doc.endUndo();
    I = inst(s.doc, w);
    CHECK(I.state == "lost" && has(I.why, "turned 40 degrees"));
    // Moved with the host (a transform): it goes along and stays cut.
    s.doc.beginUndo("back");
    {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(10000, 0, 0), P(10000, 300, 0), P(0, 300, 0), P(0, 0, 6000), P(10000, 0, 6000), P(10000, 300, 6000), P(0, 300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.replace(host, *b);
    }
    s.doc.endUndo();
    CHECK(state(s.doc, w) == "cut");
    s.doc.beginUndo("move");
    {
        std::unique_ptr<ON_Geometry> g(s.doc.find(host)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, 1000);
        g->Transform(xf);
        s.doc.replace(host, *g, &xf);
    }
    s.doc.endUndo();
    I = inst(s.doc, w);
    CHECK(I.state == "cut" && near(I.frame.origin.z, 3000 - 600 + 1000, 1e-6) && near(I.at.point.z, 4000, 1e-6));
}

// ---------------------------------------------------------------------------------------------------- openings

TEST(placement_50b_across_polysurface_edge)
{
    // A facade with a 3 degree fold at x = 5000 (two faces, an edge between them): a window across it is cut through
    // both faces at its real size.
    Session s;
    const double dy = 5000 * std::tan(3 * ON_PI / 180);
    std::unique_ptr<ON_Brep> b = prism({P(0, 0), P(5000, 0), P(10000, dy), P(10000, 300 + dy), P(5000, 300), P(0, 300)}, 6000);
    CHECK(b && b->m_F.Count() == 8);
    s.doc.beginUndo("host");
    const dn::ObjectId host = s.doc.add(*b);
    s.doc.endUndo();
    const std::string said = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " S=5000 Z=1000 Width=1400 Height=1500");
    CHECK(has(said, "placed on") && has(said, "cut through"));
    const dn::ObjectId w = s.lastId();
    const pd::Instance I = inst(s.doc, w);
    CHECK(I.state == "cut" && near(I.u1 - I.u0, 1400, 1e-6));
    // Open on both sides of the fold.
    CHECK(openAt(s.doc, host, P(4500, 0, 1750), -ON_3dVector::YAxis, 150));
    CHECK(openAt(s.doc, host, P(5500, 0.0 + 500 * std::tan(3 * ON_PI / 180), 1750), ON_3dVector(std::sin(3 * ON_PI / 180), -std::cos(3 * ON_PI / 180), 0), 150));
    // Not beyond its edges.
    CHECK(!openAt(s.doc, host, P(4200, 0, 1750), -ON_3dVector::YAxis, 150));
    CHECK(!openAt(s.doc, host, P(4500, 0, 2600), -ON_3dVector::YAxis, 150));
}

TEST(placement_50b_sketch_host)
{
    // A Sketch solid holds a window: it stays a Sketch object, with the hole.
    Session s;
    dn::SketchModel sm(s.doc.absoluteTolerance());
    dn::s1001::addPrism(sm, {P(0, 0), P(8000, 0), P(8000, 250), P(0, 250)}, ON_3dVector(0, 0, 3000));
    s.doc.beginUndo("host");
    const auto ids = dn::storeSketch(s.doc, 0, sm);
    s.doc.endUndo();
    CHECK(ids.size() == 1);
    const dn::ObjectId host = ids[0];
    const std::string said = s.line("PlaceComponent Type=sketch-window Host=" + std::to_string(host) + " S=4000 Z=900 Width=1200 Height=1500");
    CHECK(has(said, "placed on"));
    if (!dn::isSketchObject(*s.doc.find(host)) || !cut(s.doc, host)) {
        std::printf("%s  sketch object %d, host %d, %zu objects\n", said.c_str(), dn::isSketchObject(*s.doc.find(host)), cut(s.doc, host), s.doc.objects().size());
        for (const dn::Object& o : s.doc.objects()) {
            const ON_BoundingBox b = o.geometry->BoundingBox();
            std::printf("  %d: %s, box %g %g %g to %g %g %g\n", int(o.id), o.geometry->ClassId()->ClassName(), b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
        }
    }
    CHECK(dn::isSketchObject(*s.doc.find(host)) && cut(s.doc, host));
    CHECK(openAt(s.doc, host, P(4000, 0, 1650), -ON_3dVector::YAxis, 100));
    // An opening type: only the hole (its outline is the object).
    const std::string o = s.line("PlaceComponent Type=sketch-opening Host=" + std::to_string(host) + " S=6500 Z=300 Width=600 Height=2000");
    CHECK(has(o, "placed on"));
    if (!has(o, "placed on")) std::printf("%s", o.c_str());
    CHECK(ON_Curve::Cast(s.doc.find(s.lastId())->geometry.get()) != nullptr);
    CHECK(openAt(s.doc, host, P(6500, 0, 1300), -ON_3dVector::YAxis, 100));
    // Not a stair.
    const std::string st = s.line("PlaceComponent Type=stair-straight Host=" + std::to_string(host) + " S=2000 Z=0");
    CHECK(has(st, "refused") && has(st, "not placed as an opening"));
}

// ---------------------------------------------------------------------------------------------------- refusals

TEST(placement_50b_refusals)
{
    // Card 75D: the nearest-fit search's 4 s (wall time) stretched by the machine's load: under load the width hint
    // ("Nearest that fits: Width=9..") was cut short.
    struct KeepBudget {
        double was = pd::nearestFitSeconds();
        ~KeepBudget() { pd::nearestFitSeconds() = was; }
    } keep;
    pd::nearestFitSeconds() = testing::loadScaled(keep.was);
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    const std::string H = " Host=" + std::to_string(host);
    const size_t objects = s.doc.objects().size();
    // Past the host's edge.
    std::string r = s.line("PlaceComponent Type=arch-window" + H + " S=9800 Z=900 Width=1200 Height=1500");
    CHECK(has(r, "refused") && has(r, "past the host's edge") && has(r, "Nearest that fits: S=9100 Z=900"));
    if (!has(r, "S=9100 Z=900")) std::printf("%s", r.c_str());
    r = s.line("PlaceComponent" + H + " S=5000 Z=5000 Width=1200 Height=1500");
    CHECK(has(r, "refused") && has(r, "past the host's edge at its top") && has(r, "Nearest that fits: S=5000 Z=4500"));
    // Too near a corner.
    r = s.line("PlaceComponent" + H + " S=700 Z=900 Width=1200 Height=1500");
    CHECK(has(r, "refused") && has(r, "100 from a corner") && has(r, "Nearest that fits: S=900 Z=900"));
    if (!has(r, "S=900 Z=900")) std::printf("%s", r.c_str());
    CHECK(s.doc.objects().size() == objects);
    // Over another opening.
    r = s.line("PlaceComponent" + H + " S=3000 Z=900 Width=1200 Height=1500");
    CHECK(has(r, "placed on"));
    r = s.line("PlaceComponent" + H + " S=3500 Z=900 Width=1200 Height=1500");
    CHECK(has(r, "refused") && has(r, "overlaps") && has(r, "Nearest that fits: S=4200 Z=900"));
    if (!has(r, "S=4200")) std::printf("%s", r.c_str());
    // A flat panel on a surface too curved for it: a round tower 2 m across.
    std::unique_ptr<ON_Extrusion> e = curvedWall(1700, 300, 0, 359.9, 6000);
    ON_Circle circle(ON_xy_plane, 2000);
    ON_ArcCurve ac(circle);
    std::unique_ptr<ON_Extrusion> tower(ON_Extrusion::CreateFrom3dCurve(ac, &ON_xy_plane, 6000, true));
    CHECK(tower != nullptr);
    if (!tower) return;
    s.doc.beginUndo("tower");
    const dn::ObjectId t = s.doc.add(*tower);
    s.doc.endUndo();
    r = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(t) + " S=3000 Z=900 Width=1500 Height=1500 Panel=Flat");
    CHECK(has(r, "refused") && has(r, "too curved for a flat panel") && has(r, "Panel=Follow") && has(r, "Nearest that fits: Width=9"));
    // Bent with the surface, it fits.
    r = s.line("PlaceComponent Type=arch-window Host=" + std::to_string(t) + " S=3000 Z=900 Width=1500 Height=1500 Panel=Follow");
    CHECK(has(r, "placed on") && has(r, "follow"));
    CHECK(state(s.doc, s.lastId()) == "cut");
    s.line("PlaceComponent Panel=Flat Escape");
    // A moved window that no longer fits is put back (Move: the component's own transform).
    const dn::ObjectId w0 = [&] {
        for (const auto& o : s.doc.objects())
            if (pl::isPlaced(o) && pl::hostOf(s.doc, o) == host) return o.id;
        return dn::ObjectId(0);
    }();
    CHECK(w0 != 0);
    const ON_3dPoint was = inst(s.doc, w0).frame.origin;
    s.doc.beginUndo("move");
    {
        std::unique_ptr<ON_Geometry> g(s.doc.find(w0)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(-2800, 0, 0);  // to S=200: too near the corner
        g->Transform(xf);
        s.doc.replace(w0, *g, &xf);
    }
    s.doc.endUndo();
    CHECK(inst(s.doc, w0).frame.origin.DistanceTo(was) < 1e-6 && near(inst(s.doc, w0).at.s, 3000));
    bool back = false;
    for (const auto& m : s.said) back = back || has(m, "cannot go where it was moved");
    CHECK(back);
    // Moved to where it fits: its placement is read back.
    s.doc.beginUndo("move");
    {
        std::unique_ptr<ON_Geometry> g(s.doc.find(w0)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(2000, 0, 500);
        g->Transform(xf);
        s.doc.replace(w0, *g, &xf);
    }
    s.doc.endUndo();
    CHECK(near(inst(s.doc, w0).at.s, 5000, 1e-6) && near(inst(s.doc, w0).at.z, 1400, 1e-6) && state(s.doc, w0) == "cut");
}

// ---------------------------------------------------------------------------------------------------- host changes, undo

TEST(placement_50b_host_edit_and_delete)
{
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    const std::string H = " Host=" + std::to_string(host);
    s.line("PlaceComponent Type=arch-window" + H + " S=2000 Z=900 Width=1200 Height=1500");
    const dn::ObjectId a = s.lastId();
    s.line("PlaceComponent Type=arch-door" + H + " S=5000 Width=1000 Height=2200");
    const dn::ObjectId d = s.lastId();
    CHECK(state(s.doc, a) == "cut" && state(s.doc, d) == "cut" && near(inst(s.doc, d).at.z, 0));
    CHECK(pl::componentsOn(s.doc, host).size() == 2);
    CHECK(openAt(s.doc, host, P(2000, 0, 1650), -ON_3dVector::YAxis, 150) && openAt(s.doc, host, P(5000, 0, 1000), -ON_3dVector::YAxis, 150));
    // The host made taller and longer (a new form): cut again, the components where their placements say.
    s.doc.beginUndo("form");
    {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(14000, 0, 0), P(14000, 300, 0), P(0, 300, 0), P(0, 0, 9000), P(14000, 0, 9000), P(14000, 300, 9000), P(0, 300, 9000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.replace(host, *b);
    }
    s.doc.endUndo();
    CHECK(cut(s.doc, host) && openAt(s.doc, host, P(2000, 0, 1650), -ON_3dVector::YAxis, 150));
    CHECK(near(inst(s.doc, a).frame.origin.x, 2000, 1e-6) && pl::formOf(*s.doc.find(host))->BoundingBox().m_max.z == 9000);
    // A component deleted: its opening closes.
    s.doc.beginUndo("delete door");
    s.doc.remove(d);
    s.doc.endUndo();
    CHECK(!openAt(s.doc, host, P(5000, 0, 1000), -ON_3dVector::YAxis, 150) && openAt(s.doc, host, P(2000, 0, 1650), -ON_3dVector::YAxis, 150));
    // The host deleted: the window goes with it, and the step says so.
    s.doc.beginUndo("delete host");
    s.doc.remove(host);
    s.doc.endUndo();
    CHECK(!s.doc.find(a));
    bool told = false;
    for (const auto& m : s.said) told = told || has(m, "went with their host");
    CHECK(told);
    CHECK(s.doc.undo());
    CHECK(s.doc.find(a) && s.doc.find(host));
}

TEST(placement_50b_one_undo_step)
{
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    const auto plain = s.doc.find(host)->geometry;
    const size_t steps = s.doc.undoNames().size();
    s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " S=3000 Z=900");
    const dn::ObjectId w = s.lastId();
    CHECK(s.doc.undoNames().size() == steps + 1 && cut(s.doc, host));
    s.doc.setSelection({w});
    s.line("MoveComponent DS=1000 Width=1500");
    CHECK(s.doc.undoNames().size() == steps + 2 && near(inst(s.doc, w).at.s, 4000) && near(inst(s.doc, w).w, 1500));
    // A refusal leaves no step.
    s.doc.setSelection({w});
    CHECK(has(s.line("MoveComponent S=20000"), "refused"));
    CHECK(s.doc.undoNames().size() == steps + 2);
    // Reading leaves no step either.
    CHECK(has(s.line("ComponentPlacement"), "S=4000 Z=900"));
    const std::string js = s.line("ComponentPlacement Json=Yes");
    CHECK(has(js, "\"s\":4000") && has(js, "\"state\":\"cut\""));
    CHECK(s.doc.undoNames().size() == steps + 2);
    CHECK(s.doc.undo() && near(inst(s.doc, w).at.s, 3000));
    CHECK(s.doc.undo() && !s.doc.find(w) && s.doc.find(host)->geometry == plain);
}

TEST(placement_50b_3dm_round_trip)
{
    Session s;
    std::unique_ptr<ON_Extrusion> e = curvedWall(10000, 300, -20, 20, 9000);
    s.doc.beginUndo("host");
    const dn::ObjectId host = s.doc.add(*e);
    s.doc.endUndo();
    s.line("PlaceComponent Type=facade-punched Host=" + std::to_string(host) + " Corner=1 S=1500 Z=900 Width=2000 Height=1800");
    const dn::ObjectId w = s.lastId();
    CHECK(state(s.doc, w) == "cut");
    const auto before = docDigest(s.doc);
    const std::string path = (std::filesystem::temp_directory_path() / "dn_placement_50b.3dm").string();
    std::string why;
    CHECK(dn::write3dm(s.doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why));
    std::filesystem::remove(path);
    CHECK(docDigest(back) == before);
    // Its placement and the host's form came back: a step changes nothing; then the form changes and it follows.
    back.beginUndo("touch");
    const pl::Report r = pl::update(back);
    back.endUndo();
    CHECK(r.rebuilt.empty() && r.recut.empty());
    const dn::ObjectId bh = back.objects().front().id, bw = back.objects().back().id;
    CHECK(pl::isHost(*back.find(bh)) && pl::isPlaced(*back.find(bw)) && near(inst(back, bw).at.s, 1500));
    std::unique_ptr<ON_Extrusion> e2 = curvedWall(11000, 300, -20, 20, 9000);
    back.beginUndo("form");
    back.replace(bh, *e2);
    back.endUndo();
    CHECK(state(back, bw) == "cut" && near((std::atan2(inst(back, bw).frame.origin.y, inst(back, bw).frame.origin.x) + 20 * ON_PI / 180) * 11300, 1500, 0.05));
}

TEST(placement_50b_guide_examples)
{
    // The command guides' examples (data/mcp/command_guides.json), setup and example played as run_command plays them.
    {
        Session s;
        for (const char* l : {"Box 0,0,0 10000,300,0 6000", "PlaceComponent Type=arch-window Host=1 Mode=Facade S=2400 Z=900 Width=1500 Height=1600"})
            s.line(l);
        CHECK(s.doc.objects().size() == 2 && state(s.doc, s.lastId()) == "cut");
    }
    {
        Session s;
        for (const char* l : {"Box 0,0,0 10000,300,0 6000", "PlaceComponent Type=arch-window Host=1 S=2400 Z=900 Width=1500 Height=1600", "SelLast",
                              "MoveComponent DS=1200 DZ=300"})
            s.line(l);
        CHECK(near(inst(s.doc, s.lastId()).at.s, 3600) && near(inst(s.doc, s.lastId()).at.z, 1200));
    }
    {
        Session s;
        for (const char* l : {"Box 0,0,0 10000,300,0 6000", "PlaceComponent Type=arch-window Host=1 S=2400 Z=900"}) s.line(l);
        CHECK(has(s.line("ComponentPlacement Json=Yes"), "\"mode\":\"facade\""));
    }
}

TEST(placement_50b_host_with_history)
{
    // A tower made by ExtrudeCrv with history keeps its history when its openings are cut: its circle made an ellipse
    // makes the tower again, and the windows are placed again on it at the same S and Z.
    Session s;
    s.line("History Record=Yes");
    s.line("Circle 0,0,0 8000");
    const dn::ObjectId circle = s.lastId();
    s.doc.setSelection({circle});
    s.line("ExtrudeCrv Solid=Yes 15000");
    const dn::ObjectId tower = s.lastId();
    CHECK(tower != circle);
    s.doc.clearSelection();
    CHECK(has(s.line("PlaceComponent Type=arch-window Host=" + std::to_string(tower) + " S=3000 Z=1200 Width=1500 Height=1800 Panel=Follow"), "placed on"));
    const dn::ObjectId w = s.lastId();
    const ON_3dPoint before = inst(s.doc, w).frame.origin;
    s.doc.setSelection({circle});
    s.line("ScaleNU 0,0,0 1.4,0.8,1");
    s.doc.clearSelection();
    const ON_BoundingBox box = pl::formOf(*s.doc.find(tower))->BoundingBox();
    CHECK(near(box.m_max.x, 11200, 1) && near(box.m_max.y, 6400, 1));
    const pd::Instance I = inst(s.doc, w);
    CHECK(I.state == "cut" && near(I.at.s, 3000) && near(I.at.z, 1200) && I.frame.origin.DistanceTo(before) > 100);
    CHECK(cut(s.doc, tower));
    s.line("History Record=No");
}

TEST(placement_50b_type_edit_remakes)
{
    // Editing the type in the document makes its placed components again (same placement, new frame).
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " S=3000 Z=900");
    const dn::ObjectId w = s.lastId();
    const auto before = geomDigest(s.doc.find(w)->geometry.get());
    s.line("ComponentType Edit=arch-window FrameWidth=120");
    CHECK(geomDigest(s.doc.find(w)->geometry.get()) != before && state(s.doc, w) == "cut" && near(inst(s.doc, w).at.s, 3000));
}

TEST(placement_50b_face_shorter_than_s)
{
    // The facade gets shorter than S: the window is not carried round the corner onto the next face; it is lost, said.
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " S=9000 Z=900 Width=1000 Height=1500");
    const dn::ObjectId w = s.lastId();
    const ON_3dPoint was = inst(s.doc, w).frame.origin;
    CHECK(state(s.doc, w) == "cut");
    auto box = [&](double len) {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(len, 0, 0), P(len, 300, 0), P(0, 300, 0), P(0, 0, 6000), P(len, 0, 6000), P(len, 300, 6000), P(0, 300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.beginUndo("form");
        s.doc.replace(host, *b);
        s.doc.endUndo();
    };
    box(6000);
    CHECK(state(s.doc, w) == "lost" && has(inst(s.doc, w).why, "shorter than S=9000") && inst(s.doc, w).frame.origin.DistanceTo(was) < 1e-6);
    // Longer again: it is back.
    box(12000);
    CHECK(state(s.doc, w) == "cut" && near(inst(s.doc, w).frame.origin.x, 9000, 1e-6));
}

// Card 58A (batch46 L14): a component that is lost or no longer fits was drawn as it was, in the air. Now it is pale
// grey and dashed with why in its user text; when it fits again its own colour and linetype come back.
TEST(c58a_placement_off_state_shown)
{
    Session s;
    s.doc.beginUndo("host");
    const dn::ObjectId host = addBox(s.doc, 0, 0, 0, 10000, 300, 6000);
    s.doc.endUndo();
    s.line("PlaceComponent Type=arch-window Host=" + std::to_string(host) + " S=9000 Z=900 Width=1000 Height=1500");
    const dn::ObjectId w = s.lastId();
    s.doc.setObjectColor(w, ON_Color(10, 120, 200));
    const int ownLinetype = s.doc.find(w)->linetype;
    auto text = [&](const char* key) {
        for (const auto& kv : s.doc.find(w)->userStrings)
            if (kv.first == key) return kv.second;
        return std::string();
    };
    auto box = [&](double len) {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(len, 0, 0), P(len, 300, 0), P(0, 300, 0), P(0, 0, 6000), P(len, 0, 6000), P(len, 300, 6000), P(0, 300, 6000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        s.doc.beginUndo("form");
        s.doc.replace(host, *b);
        s.doc.endUndo();
    };
    box(6000);
    CHECK(state(s.doc, w) == "lost");
    const dn::Object* o = s.doc.find(w);
    std::printf("  lost: colour %d,%d,%d, linetype %d, state \"%s\"\n", o->color.Red(), o->color.Green(), o->color.Blue(), o->linetype, text("Placement.State").c_str());
    CHECK(o->color == ON_Color(200, 202, 205));
    CHECK(o->linetype >= 0 && o->linetype != ownLinetype);
    CHECK(has(text("Placement.State"), "lost: ") && has(text("Placement.State"), "shorter than S=9000"));
    box(12000);
    CHECK(state(s.doc, w) == "cut");
    o = s.doc.find(w);
    CHECK(o->color == ON_Color(10, 120, 200) && o->linetype == ownLinetype);
    CHECK(text("Placement.State").empty() && text("Placement.Before").empty());
}
