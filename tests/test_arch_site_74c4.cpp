// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C4 (docs/commands/batch74_design_moves_library.md "74C4"): site elements and open sides. Each element is made of
// closed solids of its own kinds (part Site), stands where it was asked relative to the mass and inside the plot (a too
// big one made smaller, and said); a path aimed at a ring comes in through its opening down to its floor; a name wall
// stands beyond the pool; posts under the roof are the building's columns; open sides on one to four faces lose their
// walls and glass and keep columns carrying the roof; metres and millimetres alike; the measures site_share,
// path_length and open_sides; the round-3 library drafts these ops unlock run with every seed and pass their checks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
namespace af = dn::arch::fit;
using Json = dn::json::Value;

namespace {

// A small memorial hall: 20 x 12 m, one storey 5 m high, its front (south) on y = 0; metres (unit 1) or millimetres.
constexpr double kW = 20, kD = 12, kH = 5;

bld::Input hallInput(double unit, double w = kW, double d = kD, double h = kH)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(w * unit, 0), bld::Pt(w * unit, d * unit), bld::Pt(0, d * unit)};
    in.height = h * unit;
    return in;
}

std::shared_ptr<const ON_Geometry> massOf(double unit, double w = kW, double d = kD, double h = kH)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(w * unit, 0, 0), ON_3dPoint(w * unit, d * unit, 0), ON_3dPoint(0, d * unit, 0),
                       ON_3dPoint(0, 0, h * unit), ON_3dPoint(w * unit, 0, h * unit), ON_3dPoint(w * unit, d * unit, h * unit), ON_3dPoint(0, d * unit, h * unit)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

Json moveOf(const std::string& op, std::initializer_list<std::pair<const char*, Json>> fields = {})
{
    Json m = Json::object();
    m.set("op", Json::string(op));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}
Json num(double v) { return Json::number(v); }
Json str(const char* s) { return Json::string(s); }

struct Made {
    bld::Building B;
    double unit = 1;
};

// The neutral public hall with these moves, in metres or millimetres; window as given (open sides), storeys.
Made build(const std::vector<Json>& moves, double unit = 1, const std::string& window = {}, int storeys = 1, double h = kH)
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    for (const Json& m : moves) {
        CHECK(mv::withMove(style, m, withIt, why));
        style = withIt;
    }
    bld::Rules r;
    r.unit = unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    r.function = "public";
    r.storeys = storeys;
    if (!window.empty()) r.window = window;
    if (moves.empty()) r.moves = nullptr;
    Made out;
    out.unit = unit;
    out.B = bld::build(hallInput(unit, kW, kD, h), r, 1e-6 * unit);
    return out;
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

// Every edge of the brep between two faces: closed solids (several may be in one brep).
bool closed(const ON_Brep& b)
{
    if (!b.IsValid() || b.m_F.Count() == 0) return false;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() != 2) return false;
    return true;
}

// The union of the boxes of the site pieces of these kinds (all site pieces when empty, but the ground plane card 74C8
// lays under them), in metres.
ON_BoundingBox boxOf(const Made& M, const std::set<std::string>& kinds = {}, int* count = nullptr)
{
    ON_BoundingBox bb;
    int n = 0;
    for (const auto& p : M.B.pieces) {
        if (p.part != bld::Part::Site || !p.brep || (!kinds.empty() && !kinds.count(p.kind)) || (kinds.empty() && p.kind == "site_ground")) continue;
        ON_BoundingBox b = p.brep->BoundingBox();
        b.m_min = b.m_min / M.unit, b.m_max = b.m_max / M.unit;
        bb.Union(b);
        ++n;
    }
    if (count) *count = n;
    return bb;
}

bool allClosed(const Made& M)
{
    bool ok = true;
    for (const auto& p : M.B.pieces)
        if (p.part == bld::Part::Site && p.brep && !closed(*p.brep)) {
            std::printf("    %s: not closed\n", p.kind.c_str());
            ok = false;
        }
    return ok;
}

// Inside the plot: the mass's box grown by `plot` metres.
bool inPlot(const Made& M, double plot = 40)
{
    const ON_BoundingBox b = boxOf(M);
    if (!b.IsValid()) return false;
    const double e = 1e-6;
    const bool ok = b.m_min.x >= -plot - e && b.m_max.x <= kW + plot + e && b.m_min.y >= -plot - e && b.m_max.y <= kD + plot + e;
    if (!ok) std::printf("    outside the plot: %.2f %.2f .. %.2f %.2f\n", b.m_min.x, b.m_min.y, b.m_max.x, b.m_max.y);
    return ok;
}

bool hasKind(const Made& M, const std::string& kind)
{
    return std::any_of(M.B.pieces.begin(), M.B.pieces.end(), [&](const bld::Piece& p) { return p.part == bld::Part::Site && p.kind == kind && p.brep; });
}

af::Building fitOf(const Made& M)
{
    af::Building b;
    b.metre = M.unit;
    b.tol = 1e-6 * M.unit;
    b.masses = {massOf(M.unit)};
    for (const auto& p : M.B.pieces) {
        if (!p.brep) continue;
        af::Part fp;
        fp.geometry = std::shared_ptr<const ON_Geometry>(p.brep->Duplicate());
        fp.part = bld::partName(p.part);
        fp.kind = p.kind;
        fp.storey = p.storey;
        b.parts.push_back(std::move(fp));
    }
    return b;
}

double measureOf(const Made& M, const std::string& name, bool* ok = nullptr)
{
    for (const auto& [n, v] : af::measureAll(fitOf(M)))
        if (n == name) {
            if (ok) *ok = true;
            return v;
        }
    if (ok) *ok = false;
    return -1;
}

}  // namespace

TEST(arch74c4_each_element_closed_placed_in_plot)
{
    for (double unit : {1.0, 1000.0}) {
        // a pool in front (south, y < 0), 3 m off by default
        {
            Made M = build({moveOf("reflecting_pool")}, unit);
            dump(M.B);
            CHECK(M.B.moveGaps.empty());
            CHECK(hasKind(M, "site_pool") && hasKind(M, "site_water"));
            CHECK(allClosed(M));
            CHECK(inPlot(M));
            const ON_BoundingBox b = boxOf(M);
            CHECK(std::fabs(b.m_max.y + 3) < 1e-6);                        // 3 m in front of the south facade
            CHECK(std::fabs(0.5 * (b.m_min.x + b.m_max.x) - kW / 2) < 1e-6);  // on its middle
            const ON_BoundingBox w = boxOf(M, {"site_water"});
            CHECK(w.m_max.z < 0.45 && w.m_max.z > 0.3);  // under the kerb's top (edge wall)
        }
        // flush, at the end (the long axis' end on the right seen from the front: +x)
        {
            Made M = build({moveOf("reflecting_pool", {{"where", str("end")}, {"edge", str("flush")}, {"gap", num(5)}})}, unit);
            CHECK(allClosed(M) && inPlot(M));
            const ON_BoundingBox b = boxOf(M);
            CHECK(std::fabs(b.m_min.x - (kW + 5)) < 1e-6);
            CHECK(std::fabs(b.m_max.z) < 1e-6);  // flush with the ground
        }
        // a path to the front door: 50 m long by default, low walls 1 m over the ground
        {
            Made M = build({moveOf("procession_path", {{"descend", num(1)}})}, unit);
            dump(M.B);
            CHECK(hasKind(M, "site_path") && hasKind(M, "site_wall"));
            CHECK(allClosed(M) && inPlot(M));
            const ON_BoundingBox p = boxOf(M, {"site_path"});
            CHECK(std::fabs(p.m_max.y + 1.5) < 1e-6);                      // 1.5 m off the facade
            CHECK(p.m_min.y >= -40 - 1e-6);                                // shortened to the plot (40 m)
            CHECK(said(M.B.moves, "shortened"));
            CHECK(std::fabs(p.m_min.z - (-1 - 0.3)) < 1e-6);               // down 1 m (its slab 0.3 under)
            const ON_BoundingBox wl = boxOf(M, {"site_wall"});
            CHECK(std::fabs(wl.m_max.z - 1) < 1e-6);
            CHECK(std::fabs(measureOf(M, "path_length") - (p.m_max.y - p.m_min.y)) < 0.05);
        }
        // a name wall 6 m in front, the band for names on the face toward the building
        {
            Made M = build({moveOf("name_wall")}, unit);
            CHECK(hasKind(M, "site_name_wall") && hasKind(M, "site_names"));
            CHECK(allClosed(M) && inPlot(M));
            const ON_BoundingBox wl = boxOf(M, {"site_name_wall"}), nb = boxOf(M, {"site_names"});
            CHECK(std::fabs(wl.m_max.y + 6) < 1e-6);
            CHECK(nb.m_min.y > wl.m_max.y - 1e-9);  // on the building's side of it
            CHECK(std::fabs(wl.m_max.z - 2) < 1e-6);
        }
        // a field of posts behind the hall (north, y > 12)
        {
            Made M = build({moveOf("post_field", {{"where", str("back")}, {"rows", num(6)}, {"cols", num(10)}, {"jitter", num(0.2)}})}, unit);
            int n = 0;
            const ON_BoundingBox b = boxOf(M, {"site_post"}, &n);
            CHECK(n == 1);
            int posts = 0;
            for (const auto& p : M.B.pieces)
                if (p.kind == "site_post" && p.brep) posts = p.brep->m_F.Count() / 3;
            CHECK(posts == 60);
            CHECK(allClosed(M) && inPlot(M));
            CHECK(b.m_min.y > kD + 2);
        }
        // a sunken ring to the west
        {
            Made M = build({moveOf("sunken_ring", {{"where", str("W")}, {"diameter", num(20)}, {"sink", num(1.2)}})}, unit);
            dump(M.B);
            CHECK(hasKind(M, "site_ring") && hasKind(M, "site_floor") && hasKind(M, "site_steps"));
            CHECK(allClosed(M) && inPlot(M));
            const ON_BoundingBox r = boxOf(M, {"site_ring"}), f = boxOf(M, {"site_floor"});
            CHECK(std::fabs(r.m_max.x + 4) < 0.02);                   // 4 m off the west facade (a polygon round it)
            CHECK(std::fabs((r.m_max.y - r.m_min.y) - 20) < 0.05);    // 20 m across
            CHECK(std::fabs(f.m_max.z + 1.2) < 1e-6);                 // its floor 1.2 m down
            CHECK(std::fabs(r.m_max.z - 0.45) < 1e-6);                // a bench over the ground
        }
        // an arc gallery round a garden in front
        {
            Made M = build({moveOf("arc_enclosure", {{"radius", num(14)}})}, unit);
            CHECK(hasKind(M, "site_eave") && hasKind(M, "site_pier"));
            CHECK(allClosed(M) && inPlot(M));
            const ON_BoundingBox a = boxOf(M);
            CHECK(a.m_max.y < -3.5 && a.m_min.y < -20);  // its centre 4 m off, the arc bending away
        }
    }
}

TEST(arch74c4_elements_stand_by_each_other)
{
    // a ring, then a path aimed at it: in through its opening (away from the building), down to its floor; the steps go
    Made M = build({moveOf("sunken_ring", {{"diameter", num(20)}, {"sink", num(1)}, {"plot", num(50)}}),
                    moveOf("procession_path", {{"aim", str("ring")}, {"length", num(20)}, {"plot", num(50)}})});
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(!hasKind(M, "site_steps"));
    const ON_BoundingBox p = boxOf(M, {"site_path"});
    CHECK(std::fabs(p.m_max.y + 24) < 1e-6);  // the ring's centre 14 m out (4 + 10), the path from its far edge (its opening)
    CHECK(std::fabs(p.m_min.y + 44) < 1e-6);
    CHECK(std::fabs(p.m_min.z - (-1 - 0.3)) < 1e-6);
    CHECK(inPlot(M, 50));
    // a pool, then a name wall: beyond the pool, as long as it
    Made N = build({moveOf("reflecting_pool", {{"length", num(16)}, {"width", num(6)}}), moveOf("name_wall")});
    const ON_BoundingBox pool = boxOf(N, {"site_pool"}), wall = boxOf(N, {"site_name_wall"});
    CHECK(wall.m_max.y < pool.m_min.y);
    CHECK(std::fabs((wall.m_max.x - wall.m_min.x) - 16) < 1e-6);
    // aimed at a ring that is not there: at the building, said
    Made Q = build({moveOf("procession_path", {{"aim", str("ring")}, {"length", num(10)}})});
    CHECK(said(Q.B.moves, "no ring"));
    CHECK(hasKind(Q, "site_path"));
}

TEST(arch74c4_plot_roof_court_and_gaps)
{
    // a small plot: everything shrinks to it, and says so
    Made M = build({moveOf("reflecting_pool", {{"length", num(80)}, {"width", num(30)}, {"plot", num(10)}}),
                    moveOf("sunken_ring", {{"where", str("back")}, {"diameter", num(60)}, {"plot", num(10)}})});
    dump(M.B);
    CHECK(inPlot(M, 10));
    CHECK(said(M.B.moves, "smaller"));
    // a pool on the flat roof: over the roof slab
    Made R = build({moveOf("reflecting_pool", {{"where", str("roof")}})});
    dump(R.B);
    const ON_BoundingBox w = boxOf(R, {"site_water"});
    CHECK(w.IsValid() && w.m_min.z >= kH - 1e-6);
    CHECK(w.m_max.x - w.m_min.x < kW - 2);  // inside the roof's edge
    // where nowhere: a gap that says the words
    Made G = build({moveOf("reflecting_pool", {{"where", str("upstairs")}})});
    CHECK(!G.B.moveGaps.empty() && said(G.B.moveGaps, "upstairs"));
    // a style's site.elements run (no moves layer needed)
    Json style;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    Json site = Json::object(), els = Json::array();
    els.push(moveOf("reflecting_pool"));
    els.push(moveOf("name_wall"));
    site.set("elements", els);
    style.set("site", site);
    bld::Rules r;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    r.function = "public";
    CHECK(r.moves != nullptr);
    Made S;
    S.B = bld::build(hallInput(1), r, 1e-6);
    CHECK(hasKind(S, "site_pool") && hasKind(S, "site_name_wall"));
    // a site.elements entry that is no site element is refused
    Json bad = style, bs = Json::object(), be = Json::array();
    be.push(moveOf("light_slits"));
    bs.set("elements", be);
    bad.set("site", bs);
    Json ops;
    CHECK(!mv::movesOf(bad, ops, why));
    CHECK(why.find("no site element") != std::string::npos);
}

TEST(arch74c4_posts_under_the_roof)
{
    Made M = build({moveOf("post_field", {{"under_roof", Json::boolean(true)}, {"spacing", num(3)}})}, 1, "open");
    dump(M.B);
    int posts = 0;
    double top = 0;
    for (const auto& p : M.B.pieces)
        if (p.part == bld::Part::Wall && p.kind == "column" && p.brep && p.brep->m_F.Count() % 3 == 0 && p.brep->m_F.Count() > 6) {
            posts += p.brep->m_F.Count() / 3;
            top = std::max(top, p.brep->BoundingBox().m_max.z);
        }
    CHECK(posts >= 20);
    CHECK(std::fabs(top - M.B.storeys.back().z - M.B.storeys.back().height) < 1e-6);  // up to the roof slab
}

TEST(arch74c4_open_sides_one_to_four)
{
    const char* const windows[4] = {"S=open", "S=open N=open", "S=open N=open E=open", "open"};
    for (double unit : {1.0, 1000.0})
        for (int k = 0; k < 4; ++k) {
            Made M = build({}, unit, windows[k]);
            CHECK(M.B.ok);
            // each facade: walls or glass at eye height near its line, columns near it
            auto near = [&](int side, bool wantCols) {
                int n = 0;
                for (const auto& p : M.B.pieces) {
                    if (!p.brep || p.storey != 0) continue;
                    const bool col = p.part == bld::Part::Wall && p.kind == "column";
                    if (wantCols ? !col : (col || (p.part != bld::Part::Wall && p.part != bld::Part::Glass))) continue;
                    for (int f = 0; f < p.brep->m_F.Count(); ++f) {
                        const ON_BoundingBox fb = p.brep->m_F[f].BoundingBox();
                        const ON_3dPoint c = fb.Center() / unit;
                        const double d = side == 0 ? c.y : side == 1 ? kD - c.y : side == 2 ? kW - c.x : c.x;
                        // a face running along the side (not a neighbouring wall's end, 0.3 m wide, at the corner)
                        const double along = (side < 2 ? fb.m_max.x - fb.m_min.x : fb.m_max.y - fb.m_min.y) / unit;
                        if (d > -0.05 && d < 0.6 && c.z > 0.5 && c.z < kH - 0.5 && (wantCols || along > 0.6)) ++n;
                    }
                }
                return n;
            };
            const int open = k + 1;
            for (int side = 0; side < 4; ++side) {
                const bool isOpen = side < open;
                if ((near(side, false) == 0) != isOpen) std::printf("    %s unit %g side %d: %d enclosing faces near it\n", windows[k], unit, side, near(side, false));
                CHECK((near(side, false) == 0) == isOpen);
                if (isOpen) CHECK(near(side, true) > 0);
            }
            bool ok = false;
            CHECK(std::fabs(measureOf(M, "open_sides", &ok) - open) < 1e-9);
            CHECK(ok);
            // the roof is there and the columns reach it
            double colTop = 0;
            bool roof = false;
            for (const auto& p : M.B.pieces) {
                if (p.part == bld::Part::Roof) roof = true;
                if (p.part == bld::Part::Wall && p.kind == "column" && p.brep) colTop = std::max(colTop, p.brep->BoundingBox().m_max.z / unit);
            }
            CHECK(roof);
            CHECK(std::fabs(colTop - (M.B.storeys.back().z + M.B.storeys.back().height) / unit) < 1e-6);
        }
    // two storeys open all round: a rail on the upper one only; the plain hall has no open side
    Made M = build({}, 1, "open", 2, 8);
    int rails0 = 0, rails1 = 0;
    for (const auto& p : M.B.pieces)
        if (p.part == bld::Part::Frame && p.kind == "rail") (p.storey == 0 ? rails0 : rails1)++;
    CHECK(rails0 == 0 && rails1 == 1);
    Made P = build({}, 1);
    CHECK(measureOf(P, "open_sides") == 0);
    // with a thin roof slab: a market hall (the slab's own columns round it)
    Made H = build({moveOf("thin_roof_slab", {{"overhang", num(2)}})}, 1, "open");
    dump(H.B);
    CHECK(measureOf(H, "open_sides") == 4);
    CHECK(measureOf(H, "columns") >= 4);
}

TEST(arch74c4_measures_site_share)
{
    Made M = build({moveOf("reflecting_pool", {{"length", num(20)}, {"width", num(12)}})});
    bool ok = false;
    const double s = measureOf(M, "site_share", &ok);
    CHECK(ok);
    CHECK(std::fabs(s - 1.0) < 0.06);  // a pool as big as the hall
    Made P = build({}, 1);
    measureOf(P, "site_share", &ok);
    CHECK(!ok);  // no site elements: not measured
}

TEST(arch74c4_library_drafts_run)
{
    // the round-3 drafts these ops unlock (data/design_moves is card 74I's: the steps and checks proposed there)
    const char* const drafts[] = {
        R"J({"id": "open-sides", "name": "Open on every side", "name_zh": "四面开敞：外圈没有墙", "found_by": {"effect": ["大屋顶直接落在柱子上", "四面没有墙", "每层一圈开敞走廊", "a big roof on columns with no walls", "open on every side"], "situation": ["集市棚、农贸市场", "热带公园亭", "多层市政市场", "a market hall", "a park shelter in a hot climate"], "problem": ["遮雨遮阳又四面通风", "四面进人", "shade and rain cover with air from every side"]}, "applies": {"typology": ["pavilion", "low", "public"], "storeys": [1, 5], "climate": ["hot", "hot-humid", "temperate"], "site": ["any", "village", "urban"]}, "steps": [{"set": {"composition.window": "open"}}, {"op": "thin_roof_slab", "overhang": [1, 3], "thickness": [0.2, 0.4], "spacing": [4, 8], "column": [0.15, 0.3]}], "check": [{"measure": "open_sides", "min": 3, "what": "no walls on three sides or more", "what_zh": "三面以上没有墙"}, {"measure": "columns", "min": 4, "what": "the roof stands on columns", "what_zh": "屋顶落在柱上"}], "status": "ready", "cases": [{"name": "Tepoztlán Market", "architects": "Laboratorio Regional de Arquitectura, Ramírez Suárez Arquitectos", "year": 2024, "url": "https://www.archdaily.com/1034254/tepoztlan-market-laboratorio-regional-de-arquitectura-plus-ramirez-suarez-arquitectos", "learned": "Four to five storeys of open stall galleries round a tall hall."}]})J",
        R"J({"id": "post-field", "name": "A field of slim posts", "name_zh": "立杆方阵", "found_by": {"effect": ["一片细黑立杆像森林", "几十根细杆撑着一片屋面", "a grove of thin rods"], "situation": ["墓地、纪念园", "热带公园遮棚", "a burial ground", "a tropical park shelter"], "problem": ["标出几百个无名的墓", "屋面下不要墙", "mark hundreds of unnamed graves"]}, "applies": {"typology": ["pavilion"], "storeys": [1, 1], "climate": ["any"], "site": ["any"]}, "steps": [{"op": "post_field", "spacing": [1.2, 2], "height": [4, 7], "diameter": [0.05, 0.1], "jitter": [0, 0.1], "rows": [8, 14], "cols": [8, 14]}], "check": [{"measure": "kind_count", "kind": "site_post", "min": 1, "what": "a field of posts", "what_zh": "一片立杆"}], "status": "ready", "cases": [{"name": "Enslaved Burial Ground & Ancestral Memorial (Newton Plantation)", "architects": "Adjaye Associates, FORMwork (architect of record)", "year": 2026, "url": "https://www.archdaily.com/1189464/enslaved-burial-ground-and-ancestral-memorial-adjaye-associates", "learned": "A square of thin black rods, one for each of the dead."}]})J",
        R"J({"id": "procession-path", "name": "A long path leading to the centre", "name_zh": "一条引向中心的长路", "found_by": {"effect": ["两侧矮墙的长坡道", "一条直路穿过全场", "a long walled ramp leading down to the centre"], "situation": ["纪念园", "宗教场所的前导空间", "a memorial or a chapel approach"], "problem": ["人要走一段路才安静下来", "people need a walk to fall quiet"]}, "applies": {"typology": ["pavilion", "low"], "storeys": [1, 1], "climate": ["any"], "site": ["any", "slope"]}, "steps": [{"op": "procession_path", "length": [40, 70], "width": [2.5, 3.5], "low_walls": [0.9, 1.3], "descend": [0.6, 1.2], "plot": 80}], "check": [{"measure": "path_length", "min": 30, "what": "a long walk to the door", "what_zh": "走很长一段才到门口"}], "status": "ready", "cases": [{"name": "Enslaved Burial Ground & Ancestral Memorial (Newton Plantation)", "architects": "Adjaye Associates, FORMwork (architect of record)", "year": 2026, "url": "https://www.archdaily.com/1189464/enslaved-burial-ground-and-ancestral-memorial-adjaye-associates", "learned": "A walled ramp leading slowly down to the ring."}]})J",
        R"J({"id": "reflecting-pool", "name": "A sheet of still water", "name_zh": "一片浅水", "found_by": {"effect": ["一片倒映天空的浅水", "水对面一道名字墙", "a still shallow pool reflecting the sky", "a pool at the end of the hall"], "situation": ["纪念园、纪念馆、祈祷堂", "火灾、灾难纪念", "a memorial park or chapel"], "problem": ["要安静、要隔开", "从远处看得见的一个面", "quiet and distance without a wall"]}, "applies": {"typology": ["pavilion", "low", "public"], "storeys": [1, 2], "climate": ["any"], "site": ["any"]}, "steps": [{"op": "reflecting_pool", "where": {"one_of": ["front", "end"]}, "depth": [0.2, 0.4], "edge": {"one_of": ["wall", "flush"]}, "gap": [2, 6]}], "check": [{"measure": "site_share", "min": 0.25, "what": "a sheet of water as big as a good part of the hall", "what_zh": "水面有房子的一大半"}], "status": "ready", "cases": [{"name": "Chapel at the Foot of the São José Mountain Range", "architects": "MACh Arquitetos", "year": 2024, "url": "https://www.archdaily.com/1024564/chapel-at-the-foot-of-the-sao-jose-mountain-range-mach-arquitetos", "learned": "Water held in the dished roof."}]})J",
        R"J({"id": "sunken-ring", "name": "A sunken ring", "name_zh": "下沉的圆环", "found_by": {"effect": ["田野里一个巨大的红色圆环", "下沉的圆形墓地", "a great ring in a field, its floor sunk"], "situation": ["纪念园、墓地", "a memorial or burial ground"], "problem": ["圈出一块地又不在上面建造", "mark a sacred ground without building on it"]}, "applies": {"typology": ["pavilion"], "storeys": [1, 1], "climate": ["any"], "site": ["any"]}, "steps": [{"op": "sunken_ring", "diameter": [18, 30], "sink": [0.8, 1.2], "bench": [0.4, 0.6], "gap": [3, 6], "plot": 80}, {"op": "procession_path", "aim": "ring", "length": [25, 45], "width": [2.5, 3.5], "low_walls": [0.9, 1.2], "plot": 80}], "check": [{"measure": "site_share", "min": 0.8, "what": "the ring takes more ground than the building", "what_zh": "圆环占地比房子还大"}, {"measure": "path_length", "min": 15, "what": "a path leads down into it", "what_zh": "一条路引下去"}], "status": "ready", "cases": [{"name": "Enslaved Burial Ground & Ancestral Memorial (Newton Plantation)", "architects": "Adjaye Associates, FORMwork (architect of record)", "year": 2026, "url": "https://www.archdaily.com/1189464/enslaved-burial-ground-and-ancestral-memorial-adjaye-associates", "learned": "A great red ring whose wall is a bench, the ground inside sunk."}]})J",
    };
    int runs = 0, passed = 0;
    for (const char* text : drafts) {
        std::string why;
        auto e = dn::json::parse(text, &why);
        CHECK(e.has_value());
        if (!e) continue;
        const std::string id = e->str("id");
        // only the ids it names among its own (pairs, conflicts) are other entries': none here
        const auto problems = dm::validate(*e, {id});
        for (const auto& p : problems) std::printf("    %s: %s\n", id.c_str(), p.c_str());
        CHECK(problems.empty());
        for (int seed = 1; seed <= 10; ++seed) {
            const dm::Resolved r = dm::resolve(*e, seed);
            CHECK(r.ok);
            Json base, style;
            CHECK(st::resolve("neutral", base, why));
            CHECK(dm::applyTo(base, r, style, why));
            bld::Rules rules;
            rules.detail = "simple";
            rules.units = "off";
            st::toRules(style, rules, [](const std::string&) { return false; });
            rules.function = "public";
            rules.storeys = 1;
            const bld::Building B = bld::build(hallInput(1), rules, 1e-6);
            ++runs;
            bool all = B.moveGaps.empty();
            for (const auto& c : dm::checks(*e, B, {massOf(1)}, 1)) {
                if (!c.pass) std::printf("    %s seed %d: %s %.3f %s\n", id.c_str(), seed, c.measure.c_str(), c.value, c.miss.c_str());
                all = all && c.pass;
            }
            for (const auto& g : B.moveGaps) std::printf("    %s seed %d gap: %s\n", id.c_str(), seed, g.c_str());
            passed += all ? 1 : 0;
        }
    }
    std::printf("    drafts: %d of %d runs pass every check\n", passed, runs);
    CHECK(runs == 50 && passed == runs);
}
