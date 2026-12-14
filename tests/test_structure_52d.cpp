// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52D (docs/commands/batch52_structure.md, "52D"): quick numbers for a laid-out structure. What to leave (a truss
// span/10–1/15, a frame's beam from its bay, a gridshell member by curvature, a shell's thickness with its thickened
// edge, a cantilever truss 1/5–1/8 of the cantilever); the checks against their common ranges (a flat shell's thrust, a
// dense or sparse grid, the longest piece, the cantilever ratio), red with by how much; panel flatness with its advice
// (triangles flat, isoparametric quads on a hypar warped past cold-bent glass); the data (every system has its quick
// block, the schema checks it); JSON there and back; millimetre and metre models alike; the card (items inside it, red
// only when something is out, side by side, dark); the summary dot, 51B's schedule and the comparison table.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/StructureLayout.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"
#include "core/arch/Schedule.h"
#include "testing.h"

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A spherical cap of radius R from the top down `downDeg`, its rim on z = 0.
std::shared_ptr<const ON_Geometry> cap(double R, double downDeg, double scale = 1)
{
    R *= scale;
    const double a = downDeg * ON_PI / 180;
    const double zRim = R * std::cos(a);
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -zRim), ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(ON_PI / 2 - a, ON_PI / 2));
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint(0, 0, -zRim), ON_3dPoint(0, 0, 1 - zRim));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

std::shared_ptr<const ON_Geometry> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                       ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// A hyperbolic paraboloid over a square of side 2a: two opposite corners on the ground, the other two `h` up.
std::shared_ptr<const ON_Geometry> saddle(double a, double h, double scale = 1)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    s->SetCV(0, 0, ON_3dPoint(-a, -a, h) * scale);
    s->SetCV(1, 0, ON_3dPoint(a, -a, 0) * scale);
    s->SetCV(0, 1, ON_3dPoint(-a, a, 0) * scale);
    s->SetCV(1, 1, ON_3dPoint(a, a, h) * scale);
    return brepOf(s);
}

// A block on the ground with an arm cantilevering `arm` out at the top.
std::shared_ptr<const ON_Geometry> cantilevered(double arm)
{
    ON_Brep* b = ON_Brep::New();
    ON_Brep* lower = ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 20, 0), ON_3dPoint(0, 20, 0),
                                                         ON_3dPoint(0, 0, 24), ON_3dPoint(20, 0, 24), ON_3dPoint(20, 20, 24), ON_3dPoint(0, 20, 24)}
                                    .data());
    ON_Brep* top = ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(20, 0, 14), ON_3dPoint(20 + arm, 0, 14), ON_3dPoint(20 + arm, 20, 14), ON_3dPoint(20, 20, 14),
                                                       ON_3dPoint(20, 0, 24), ON_3dPoint(20 + arm, 0, 24), ON_3dPoint(20 + arm, 20, 24), ON_3dPoint(20, 20, 24)}
                                  .data());
    b->Append(*lower);
    b->Append(*top);
    delete lower;
    delete top;
    return std::shared_ptr<const ON_Geometry>(b);
}

st::LayoutResult lay(std::shared_ptr<const ON_Geometry> form, const std::string& system, st::Grid grid = st::Grid::Auto, double mpu = 1, double spacing = 0)
{
    st::LayoutRequest rq;
    rq.forms = {std::move(form)};
    rq.system = system;
    rq.grid = grid;
    rq.metersPerUnit = mpu;
    rq.spacing = spacing;
    return st::layout(rq);
}

const st::QuickCheck* checkOf(const st::Quick& q, const std::string& id)
{
    for (const auto& c : q.checks)
        if (c.id == id) return &c;
    return nullptr;
}

const st::QuickSize* sizeOf(const st::Quick& q, const std::string& name)
{
    for (const auto& s : q.sizes)
        if (s.name == name) return &s;
    return nullptr;
}

void show(const char* what, const st::Quick& q)
{
    std::printf("  %s: %s\n", what, st::quickLine(q, false).c_str());
    for (const auto& s : q.sizes)
        std::printf("    %s%s %.0f mm (%.0f-%.0f)%s\n", s.zone ? "[zone] " : "", s.name.c_str(), s.mm, s.loMm, s.hiMm, s.drawnMm > 0 ? " drawn smaller" : "");
    for (const auto& c : q.checks) std::printf("    %s %s\n", c.ok ? "ok " : "OUT", c.text.c_str());
    if (q.panels.applies)
        std::printf("    panels %d: %d flat, %d cold-bent, %d beyond, warp %.0f mm (%s)\n", q.panels.panels, q.panels.flat, q.panels.coldBent, q.panels.beyond,
                    q.panels.maxWarpMm, q.panels.adviceKey.c_str());
}

bool hasRed(const DiagramTile& t, const DiagramColor& red)
{
    for (const auto& it : t.items)
        if ((it.fill && it.fillColor == red) || (it.stroke && it.strokeColor == red)) return true;
    return false;
}

}  // namespace

TEST(structure_52d_truss_depth_from_the_span)
{
    const auto r = lay(box(36, 24, 8), "planar_trusses");
    CHECK(r.ok);
    const st::Quick q = st::quick(r);
    show("trusses", q);
    const st::QuickSize* z = q.zone();
    CHECK(z != nullptr);
    if (z) {
        const double span = r.read.f.span * 1000;  // metres model
        CHECK(z->name == "Truss depth");
        CHECK(z->mm >= span / 15 - 1 && z->mm <= span / 10 + 1);
        CHECK(z->loMm < z->hiMm);
        CHECK(z->rule.find("1/10–1/15 of the span") != std::string::npos);
    }
    CHECK(st::quickLine(q, false).find("leave about") != std::string::npos);
    CHECK(st::quickLine(q, true).find("大概留") != std::string::npos);
}

TEST(structure_52d_frame_beam_from_the_bay)
{
    const auto r = lay(box(36, 24, 12), "regular_skin");
    CHECK(r.ok);
    const st::Quick q = st::quick(r);
    show("frame", q);
    const st::QuickSize* z = q.zone();
    CHECK(z != nullptr && z->name == "Primary beam depth");
    // A steel beam about 1/20 of its bay (1/18–1/22).
    if (z) CHECK(z->mm >= q.spacingM * 1000 / 22 - 1 && z->mm <= q.spacingM * 1000 / 18 + 1);
    CHECK(checkOf(q, "panel_m") && checkOf(q, "panel_m")->label == "Column bay"  /* card 77K: was "Column grid" */);
}

TEST(structure_52d_gridshell_member_by_curvature)
{
    // A hemisphere (rise/span 0.5) takes the thin end, 1/100; a shallow cap (about 0.1) the deep end, 1/50.
    const auto deep = st::quick(lay(cap(15, 90), "steel_gridshell"));
    const auto shallow = st::quick(lay(cap(40, 25), "steel_gridshell"));
    show("hemisphere", deep);
    show("shallow cap", shallow);
    const st::QuickSize* a = deep.zone();
    const st::QuickSize* b = shallow.zone();
    CHECK(a && b);
    if (a && b) {
        CHECK(a->rule.find("by curvature") != std::string::npos);
        CHECK(std::fabs(a->mm - 30000.0 / 100) < 15);       // the hemisphere's span is its 30 m diameter
        const double spanB = 2 * 40 * std::sin(25 * ON_PI / 180) * 1000;
        CHECK(std::fabs(b->mm - spanB / 50) < 0.08 * spanB / 50);
    }
}

TEST(structure_52d_shell_thickness_and_edges)
{
    const auto q = st::quick(lay(cap(20, 50), "thin_concrete_shell"));
    show("shell", q);
    int zone = 0;
    for (const auto& s : q.sizes) zone += s.zone ? 1 : 0;
    CHECK(zone == 3);
    const st::QuickSize* t = sizeOf(q, "Shell thickness (starting value)");
    const st::QuickSize* e = sizeOf(q, "Edge thickening");
    CHECK(t && e);
    if (t && e) {
        CHECK(t->mm >= 70 && t->mm <= 120);
        CHECK(e->mm > t->mm);  // thicker at the edges
    }
    CHECK(q.shellMm > 0);
}

TEST(structure_52d_flat_shell_too_much_thrust)
{
    // A very shallow cap: rise/span about 1/19 is under the shell's common 1/10: red, with by how much and advice.
    const auto flat = st::quick(lay(cap(60, 15), "thin_concrete_shell"));
    show("flat shell", flat);
    const st::QuickCheck* c = checkOf(flat, "rise_span");
    CHECK(c && !c->ok && c->over < 0);
    if (c) {
        CHECK(c->text.find("under the common") != std::string::npos);
        CHECK(c->advice.find("thrust") != std::string::npos);
        CHECK(c->textZh.find("矢跨比") != std::string::npos);
    }
    CHECK(flat.failing >= 1);
    // A good dome passes it.
    const auto dome = st::quick(lay(cap(20, 60), "thin_concrete_shell"));
    const st::QuickCheck* d = checkOf(dome, "rise_span");
    CHECK(d && d->ok);
}

TEST(structure_52d_grid_dense_sparse_and_long_pieces)
{
    const auto dense = st::quick(lay(cap(15, 80), "steel_gridshell", st::Grid::Auto, 1, 0.8));
    const auto sparse = st::quick(lay(cap(15, 80), "steel_gridshell", st::Grid::Auto, 1, 6));
    show("dense", dense);
    show("sparse", sparse);
    const st::QuickCheck* d = checkOf(dense, "panel_m");
    const st::QuickCheck* s = checkOf(sparse, "panel_m");
    CHECK(d && !d->ok && d->over < 0 && d->advice.find("dense") != std::string::npos);
    CHECK(s && !s->ok && s->over > 0 && s->advice.find("large") != std::string::npos);
    // Pieces between joints: ordinary on a 2 m grid, past a truck on a 14 m one.
    const auto ok = st::quick(lay(cap(15, 80), "steel_gridshell"));
    CHECK(checkOf(ok, "member_m") && checkOf(ok, "member_m")->ok);
    CHECK(ok.longestPieceM > 1 && ok.longestPieceM < 5);
    const auto longOnes = st::quick(lay(cap(40, 80), "steel_gridshell", st::Grid::Auto, 1, 14));
    show("long pieces", longOnes);
    const st::QuickCheck* m = checkOf(longOnes, "member_m");
    CHECK(m && !m->ok && m->over > 0 && longOnes.longPieces > 0);
    if (m) CHECK(m->advice.find("splice") != std::string::npos);
}

TEST(structure_52d_cantilever_ratio_and_truss)
{
    // A regular frame in a block with an 18 m arm: a cantilever truss is added and sized 1/5–1/8 of the cantilever;
    // trusses on it: the cantilever ratio over a third of the back span is red.
    const auto f = lay(cantilevered(18), "regular_skin");
    CHECK(f.ok);
    const st::Quick qf = st::quick(f);
    show("cantilever frame", qf);
    const st::QuickSize* t = sizeOf(qf, "Cantilever truss depth");
    const auto r = lay(cantilevered(18), "planar_trusses");
    const st::Quick q = st::quick(r);
    show("cantilever trusses", q);
    CHECK(t != nullptr);
    if (t) {
        const double L = f.read.f.cantilever * 1000;
        CHECK(std::fabs(t->mm - L / 6) < 1);
        CHECK(std::fabs(t->loMm - L / 8) < 1 && std::fabs(t->hiMm - L / 5) < 1);
        CHECK(t->rule.find("1/5–1/8 of the cantilever") != std::string::npos);
    }
    const st::QuickCheck* c = checkOf(q, "cantilever_ratio");
    CHECK(c && !c->ok && c->over > 0);
    // A short arm passes.
    const auto s = st::quick(lay(cantilevered(4), "planar_trusses"));
    const st::QuickCheck* c2 = checkOf(s, "cantilever_ratio");
    CHECK(c2 == nullptr || c2->ok);
}

TEST(structure_52d_panel_flatness)
{
    // On a hyperbolic paraboloid: triangles are flat; even quads (isoparametric) of 2.2 m warp within cold-bent glass, of
    // 3.5 m past it; the principal curvature lines give flat quads.
    const auto tri = st::quick(lay(saddle(12, 8), "steel_gridshell"));
    const auto small = st::quick(lay(saddle(12, 8), "steel_gridshell", st::Grid::Quads));
    const auto quads = st::quick(lay(saddle(12, 8), "steel_gridshell", st::Grid::Quads, 1, 3.5));
    const auto curv = st::quick(lay(saddle(12, 8), "steel_gridshell", st::Grid::Curvature, 1, 3.5));
    show("hypar small quads", small);
    CHECK(small.panels.coldBent > 0 && small.panels.beyond == 0 && small.panels.adviceKey == "cold_bent");
    show("hypar triangles", tri);
    show("hypar quads", quads);
    show("hypar curvature", curv);
    CHECK(tri.panels.applies && tri.panels.beyond == 0 && tri.panels.coldBent == 0 && tri.panels.adviceKey == "flat");
    CHECK(quads.panels.applies && quads.panels.beyond > 0 && quads.panels.adviceKey == "beyond");
    CHECK(quads.panels.advice.find("triangles") != std::string::npos);
    CHECK(quads.panels.flat + quads.panels.coldBent + quads.panels.beyond == quads.panels.panels);
    CHECK(quads.panels.maxWarpMm > 50);
    CHECK(curv.panels.beyond < quads.panels.beyond);
    // The pieces of the curvature-line quads are cut at their crossings.
    CHECK(curv.longestPieceM < 8);
    // A membrane takes the warp.
    const auto net = st::quick(lay(saddle(12, 8), "cable_net_membrane"));
    CHECK(!net.panels.applies || net.panels.adviceKey == "membrane" || net.panels.adviceKey == "flat");
}

TEST(structure_52d_every_system_has_quick_numbers)
{
    const auto& lib = st::builtInLibrary();
    CHECK(lib.errors.empty());
    for (const auto& e : lib.errors) std::printf("  %s\n", e.c_str());
    for (const auto& s : lib.systems) {
        CHECK(s.quick.isObject() && s.quick.get("zone") && s.quick.get("checks"));
        // The zone names a size of the default material.
        const st::MaterialRule* m = s.material("");
        bool found = false;
        if (const auto* z = s.quick.get("zone"))
            for (const auto& e : z->items)
                for (const auto& n : e.get("sizes")->items)
                    for (const auto& r : m->sizes) found = found || r.member == n.s;
        if (!found) std::printf("  %s: no zone size in its default material\n", s.id.c_str());
        CHECK(found);
    }
    // The schema refuses an unknown check.
    std::string bad = R"({"id": "x", "name": "x", "name_zh": "x", "family": "truss", "summary": "", "summary_zh": "", "why": "", "why_zh": "",
        "fit": {"curvature": {"positive": 0, "negative": 0, "single": 0, "flat": 0}, "support": {"edge": 0, "points": 0, "little": 0, "none": 0}},
        "quick": {"checks": {"depth_m": {"max": 3}}},
        "materials": [{"material": "steel", "sizes": []}], "draw": {"grid": "x", "members": "x", "supports": "x"}, "references": []})";
    const auto l = st::loadLibrary({{"bad.json", bad}});
    bool said = false;
    for (const auto& e : l.errors) said = said || e.find("quick.checks") != std::string::npos;
    CHECK(said);
    // Every system lays out with quick numbers and a card.
    for (const auto& s : lib.systems) {
        std::shared_ptr<const ON_Geometry> form = s.family == "frame" ? box(30, 24, 30) : s.family == "truss" ? box(36, 24, 8) : cap(15, 70);
        if (s.id == "core_megatruss" || s.id == "suspended") form = cantilevered(14);
        const auto r = lay(form, s.id);
        if (!r.ok) {
            std::printf("  %s: %s\n", s.id.c_str(), r.error.c_str());
            continue;
        }
        const st::Quick q = st::quick(r);
        if (!q.zone()) std::printf("  %s: nothing to leave\n", s.id.c_str());
        CHECK(q.zone() != nullptr);
        CHECK(!q.checks.empty());
        const auto c = st::card(q, diagramStyle(), {});
        CHECK(c.height > 150 && !c.tile.items.empty());
    }
}

TEST(structure_52d_json_round_trip_and_units)
{
    const auto a = st::quick(lay(cap(15, 80), "steel_gridshell"));
    const auto back = st::quickFromJson(st::quickJson(a));
    CHECK(back.has_value());
    if (back) {
        CHECK(back->system == a.system && back->checks.size() == a.checks.size() && back->sizes.size() == a.sizes.size());
        CHECK(back->failing == a.failing && back->panels.panels == a.panels.panels);
        CHECK(back->zone() && std::fabs(back->zone()->mm - a.zone()->mm) < 10);
    }
    // A millimetre model gives the same numbers.
    const auto mm = st::quick(lay(cap(15, 80, 1000), "steel_gridshell", st::Grid::Auto, 0.001));
    CHECK(mm.zone() && a.zone() && std::fabs(mm.zone()->mm - a.zone()->mm) < 1);
    CHECK(std::fabs(mm.spacingM - a.spacingM) < 1e-6 && mm.checks.size() == a.checks.size());
    for (size_t i = 0; i < std::min(mm.checks.size(), a.checks.size()); ++i) {
        // The pieces follow 52C's nodes, which a millimetre model merges a little differently.
        const double tol = a.checks[i].id == "member_m" ? 0.15 : 1e-2;
        const bool same = std::fabs(mm.checks[i].value - a.checks[i].value) < tol * std::max(1.0, a.checks[i].value);
        if (!same) std::printf("  %s: %.4f (mm) %.4f (m)\n", a.checks[i].id.c_str(), mm.checks[i].value, a.checks[i].value);
        CHECK(same);
    }
    // The layout's JSON carries them, the report says them.
    CHECK(json::write(st::layoutJson(lay(cap(15, 80), "steel_gridshell"))).find("\"quick\"") != std::string::npos);
    const std::string rep = st::layoutReport(lay(cap(15, 80), "steel_gridshell"), false);
    CHECK(rep.find("Quick numbers") != std::string::npos && rep.find("Leave about") != std::string::npos);
    CHECK(st::layoutReport(lay(cap(15, 80), "steel_gridshell"), true).find("大概要留") != std::string::npos);
}

TEST(structure_52d_card)
{
    const DiagramStyle& style = diagramStyle();
    const DiagramColor red = style.color("op");
    const auto good = st::quick(lay(cap(15, 80), "steel_gridshell"));
    const auto bad = st::quick(lay(cap(60, 15), "thin_concrete_shell"));
    st::QuickCardOptions o;
    o.width = 300;
    const auto cg = st::card(good, style, o);
    const auto cb = st::card(bad, style, o);
    std::printf("  card heights %.0f, %.0f; %zu, %zu items; failing %d, %d\n", cg.height, cb.height, cg.tile.items.size(), cb.tile.items.size(), good.failing, bad.failing);
    const bool goodOut = good.failing > 0 || good.panels.beyond > 0;
    CHECK(goodOut ? hasRed(cg.tile, red) : !hasRed(cg.tile, red));
    CHECK(bad.failing > 0 && hasRed(cb.tile, red));
    // Everything inside the card.
    for (const auto* c : {&cg, &cb})
        for (const auto& it : c->tile.items) {
            const ON_BoundingBox b = it.box();
            if (!b.IsValid()) continue;
            if (b.m_min.x < -0.5 || b.m_max.x > o.width + 0.5 || b.m_max.y > c->height + 0.5) {
                std::printf("  outside: \"%s\" %.1f..%.1f, %.1f\n", it.text.c_str(), b.m_min.x, b.m_max.x, b.m_max.y);
                CHECK(false);
            }
        }
    // The wording says what it is.
    bool notDesign = false, leave = false;
    for (const auto& it : cg.tile.items) notDesign = notDesign || it.text.find("not a design") != std::string::npos, leave = leave || it.text == "LEAVE ABOUT";
    CHECK(notDesign && leave);
    st::QuickCardOptions z = o;
    z.zh = true;
    bool zh = false;
    for (const auto& it : st::card(bad, style, z).tile.items) zh = zh || it.text.find("不是设计") != std::string::npos;
    CHECK(zh);
    // Side by side on one sheet; dark.
    const auto sheet = st::cardSheet({good, bad, good}, style, o);
    CHECK(sheet.tiles.size() == 3 && sheet.width > 3 * o.width && sheet.tiles[2].x > 2 * o.width);
    double minX = 1e9;
    for (const auto& it : sheet.tiles[2].items)
        if (it.box().IsValid()) minX = std::min(minX, it.box().m_min.x);
    CHECK(minX >= sheet.tiles[2].x - 0.5);
    const DiagramStyle dark = st::darkCardStyle(style);
    CHECK(!(dark.color("paper") == style.color("paper")) && !(dark.color("ink") == style.color("ink")));
    CHECK(!diagramSvg(st::cardSheet({bad}, dark, o)).empty());
}

TEST(structure_52d_summary_schedule_and_comparison)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*cap(15, 80));
    st::LayoutArgs args;
    args.system = "steel_gridshell";
    const auto run = st::layoutAndBake(doc, {id}, args);
    CHECK(run.result.ok);
    const auto qs = st::layoutQuicks(doc);
    CHECK(qs.size() == 1);
    if (!qs.empty()) {
        CHECK(qs[0].system == "steel_gridshell" && qs[0].zone());
        CHECK(!qs[0].checks.empty());
    }
    CHECK(st::layoutQuicks(doc, "Steel_Gridshell").size() == 1 && st::layoutQuicks(doc, "space_frame").empty());
    const auto table = arch::schedule::compute(doc);
    CHECK(table.structure.size() == 1);
    if (!table.structure.empty()) {
        CHECK(table.structure[0].outOfRange >= 0 && table.structure[0].leaveMm > 0);
        CHECK(table.structure[0].quick.find("leave about") != std::string::npos);
    }
    CHECK(arch::schedule::csv(table).find("leave_mm,out_of_range") != std::string::npos);
    CHECK(json::write(arch::schedule::toJson(table)).find("\"out_of_range\"") != std::string::npos);
    // The comparison table has the two columns.
    const auto r = lay(cap(15, 80), "steel_gridshell");
    const std::string t = st::compareTable({st::compareRow(r, 80)}, false);
    CHECK(t.find("leave | out of range") != std::string::npos);
    CHECK(st::compareRow(r, 80).leaveMm > 0);
}
