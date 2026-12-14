// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C8 (docs/commands/batch74_design_moves_library.md "74C8 完成"): below grade. A ground plane round the building,
// open where something goes down; stair holes cut through it with closed stairs and escalators going down to the level
// below (a hall under a deck, or lined walls down to a floor); a sunken court, lightwells, the building set down; a cover
// of each kind over each hole, sized to it; the 74C4 ring and pool cut into the ground; metres and millimetres alike;
// below_grade_depth, stair_hole_count, ground_open_share; the round-3 drafts these ops unlock run and pass their checks.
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

// A metro entrance's mass: 12 x 6 m, one storey 4 m high, its long side on y = 0 (south, the street).
struct Box {
    double w = 12, d = 6, h = 4;
};

bld::Input inputOf(double unit, const Box& b)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(b.w * unit, 0), bld::Pt(b.w * unit, b.d * unit), bld::Pt(0, b.d * unit)};
    in.height = b.h * unit;
    return in;
}

std::shared_ptr<const ON_Geometry> massOf(double unit, const Box& b)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(b.w * unit, 0, 0), ON_3dPoint(b.w * unit, b.d * unit, 0), ON_3dPoint(0, b.d * unit, 0),
                       ON_3dPoint(0, 0, b.h * unit), ON_3dPoint(b.w * unit, 0, b.h * unit), ON_3dPoint(b.w * unit, b.d * unit, b.h * unit), ON_3dPoint(0, b.d * unit, b.h * unit)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

Json parse(const char* text)
{
    std::string why;
    auto j = dn::json::parse(text, &why);
    if (!j) std::printf("    bad json: %s\n", why.c_str());
    return j ? *j : Json::object();
}

struct Made {
    bld::Building B;
    double unit = 1;
    Box box;
};

Made build(const std::vector<Json>& moves, double unit = 1, Box box = {}, int storeys = 1)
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
    Made out;
    out.unit = unit;
    out.box = box;
    out.B = bld::build(inputOf(unit, box), r, 1e-6 * unit);
    return out;
}

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

bool closed(const ON_Brep& b)
{
    if (!b.IsValid() || b.m_F.Count() == 0) return false;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() != 2) return false;
    return true;
}

// Pieces of a kind (a prefix ending in _ takes every kind starting with it), their box in metres.
ON_BoundingBox boxOf(const Made& M, const std::string& kind, int* count = nullptr)
{
    ON_BoundingBox bb;
    int n = 0;
    const bool prefix = !kind.empty() && kind.back() == '_';
    for (const auto& p : M.B.pieces) {
        if (!p.brep || !(prefix ? p.kind.rfind(kind, 0) == 0 : p.kind == kind)) continue;
        ON_BoundingBox b = p.brep->BoundingBox();
        b.m_min = b.m_min / M.unit, b.m_max = b.m_max / M.unit;
        bb.Union(b);
        ++n;
    }
    if (count) *count = n;
    return bb;
}

int countOf(const Made& M, const std::string& kind)
{
    int n = 0;
    boxOf(M, kind, &n);
    return n;
}

// Every piece this card makes (the ground, below, covers) a closed solid.
bool allClosed(const Made& M)
{
    bool ok = true;
    for (const auto& p : M.B.pieces)
        if (p.brep && (p.kind == "site_ground" || p.kind.rfind("below_", 0) == 0 || p.kind.rfind("cover_", 0) == 0 || p.part == bld::Part::Site) && !closed(*p.brep)) {
            std::printf("    %s: not closed\n", p.kind.c_str());
            ok = false;
        }
    return ok;
}

af::Building fitOf(const Made& M)
{
    af::Building b;
    b.metre = M.unit;
    b.tol = 1e-6 * M.unit;
    b.masses = {massOf(M.unit, M.box)};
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

// Is plan point (x, y) (metres) under the ground slab's top face, i.e. covered by the ground?
bool groundAt(const Made& M, double x, double y)
{
    for (const auto& p : M.B.pieces) {
        if (p.kind != "site_ground" || !p.brep) continue;
        for (int fi = 0; fi < p.brep->m_F.Count(); ++fi) {
            // a level face (the top or the foot) holding the point inside its outer loop and outside its holes
            const ON_BrepFace& f = p.brep->m_F[fi];
            ON_BoundingBox fb = f.BoundingBox();
            if (fb.m_max.z - fb.m_min.z > 1e-6 * M.unit) continue;
            // inside the outer loop and outside the holes, by the 3D loops (polygons)
            auto inLoop = [&](const ON_BrepLoop& l) {
                std::vector<ON_2dPoint> pts;
                for (int k = 0; k < l.m_ti.Count(); ++k) {
                    const ON_BrepTrim& t = p.brep->m_T[l.m_ti[k]];
                    if (t.m_vi[0] >= 0) pts.push_back(ON_2dPoint(p.brep->m_V[t.m_vi[0]].point.x, p.brep->m_V[t.m_vi[0]].point.y));
                }
                bool c = false;
                const ON_2dPoint q(x * M.unit, y * M.unit);
                for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++)
                    if ((pts[i].y > q.y) != (pts[j].y > q.y) && q.x < (pts[j].x - pts[i].x) * (q.y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x) c = !c;
                return c;
            };
            bool in = false;
            for (int li = 0; li < f.m_li.Count(); ++li) {
                const ON_BrepLoop& l = p.brep->m_L[f.m_li[li]];
                if (l.m_type == ON_BrepLoop::outer) in = inLoop(l);
            }
            for (int li = 0; li < f.m_li.Count() && in; ++li) {
                const ON_BrepLoop& l = p.brep->m_L[f.m_li[li]];
                if (l.m_type == ON_BrepLoop::inner && inLoop(l)) in = false;
            }
            if (in) return true;
        }
    }
    return false;
}

Json op(const char* text) { return parse(text); }

}  // namespace

TEST(below74c8_stair_hole_in_the_buildings_place)
{
    Made M = build({op(R"({"op": "below_grade"})")});
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(said(M.B.moves, "stair hole 12 m x 6 m"));
    CHECK(said(M.B.moves, "taken off"));
    // nothing of the building above the ground is left: the entrance is its hole
    for (const auto& p : M.B.pieces) CHECK(p.part == bld::Part::Site || p.kind.rfind("below_", 0) == 0);
    CHECK(allClosed(M));
    CHECK(countOf(M, "site_ground") == 1);
    CHECK(countOf(M, "below_hole") == 1);
    // the ground: top at 0, open over the hole, closed beside it
    const ON_BoundingBox g = boxOf(M, "site_ground");
    CHECK(std::fabs(g.m_max.z) < 1e-9 && std::fabs(g.m_min.z + 0.3) < 1e-9);
    CHECK(!groundAt(M, 6, 3));
    CHECK(groundAt(M, 6, -2));
    CHECK(groundAt(M, -2, 3));
    // the stairs: from the ground down to the hall's floor 5.5 m under it, in the hole's plan
    const ON_BoundingBox s = boxOf(M, "below_stairs");
    CHECK(std::fabs(s.m_max.z) < 1e-9 && std::fabs(s.m_min.z + 5.5) < 1e-6);
    CHECK(s.m_min.y >= -1e-6 && s.m_max.y <= 6 + 1e-6);
    // the hall's floor at -5.5 (its top), its deck under the ground slab
    const ON_BoundingBox f = boxOf(M, "below_floor");
    CHECK(std::fabs(f.m_max.z + 5.5) < 1e-6);
    const ON_BoundingBox d = boxOf(M, "below_roof");
    CHECK(std::fabs(d.m_max.z + 0.3) < 1e-6 && std::fabs(d.m_min.z + 1.1) < 1e-6);
    // the parapet stands on the ground, 1.1 m
    const ON_BoundingBox pp = boxOf(M, "below_hole");
    CHECK(std::fabs(pp.m_min.z) < 1e-9 && std::fabs(pp.m_max.z - 1.1) < 1e-9);
    // measures
    bool ok = false;
    CHECK(std::fabs(measureOf(M, "below_grade_depth", &ok) - 5.5) < 1e-6 && ok);
    CHECK(measureOf(M, "stair_hole_count") == 1);
    const double open = measureOf(M, "ground_open_share", &ok);
    std::printf("    ground open %.3f\n", open);
    CHECK(ok && open > 0.03 && open < 0.5);
    // the stair goes down away from the entry end: high at one end, its foot landing at the other
    bool sawStair = false;
    for (const auto& p : M.B.pieces)
        if (p.kind == "below_stairs" && p.brep) {
            sawStair = true;
            double zEast = -1e9, zWest = -1e9;
            for (int v = 0; v < p.brep->m_V.Count(); ++v) {
                const ON_3dPoint q = p.brep->m_V[v].point;
                if (q.x > 11) zEast = std::max(zEast, q.z);
                if (q.x < 1) zWest = std::max(zWest, q.z);
            }
            CHECK(std::fabs(zEast - zWest) > 2);  // one end at the ground, the other well down
        }
    CHECK(sawStair);
}

TEST(below74c8_escalators_beside_holes_and_no_hall)
{
    // two holes off the front, escalators and a stair each, no hall: lined walls all the way down
    Made M = build({op(R"({"op": "below_grade", "hall": "none", "depth": 6, "stair_hole": {"where": "front", "count": 2, "width": 6, "escalator": true, "gap": 4}})")});
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(allClosed(M));
    CHECK(countOf(M, "below_hole") == 2);
    CHECK(countOf(M, "below_escalator") == 2);
    CHECK(countOf(M, "below_balustrade") == 2);
    CHECK(countOf(M, "below_hole_wall") == 2);
    CHECK(countOf(M, "below_roof") == 0);
    // the building stays (the holes are beside it)
    CHECK(std::any_of(M.B.pieces.begin(), M.B.pieces.end(), [](const bld::Piece& p) { return p.part == bld::Part::Wall; }));
    // in front of it (south, y < 0), lined down to 6 m
    const ON_BoundingBox h = boxOf(M, "below_hole_wall");
    CHECK(h.m_max.y < 0 && std::fabs(h.m_min.z + 6.4) < 1e-6 && std::fabs(h.m_max.z) < 1e-9);
    const ON_BoundingBox e = boxOf(M, "below_escalator");
    CHECK(std::fabs(e.m_min.z + 6) < 1e-6 && e.m_max.z <= 1e-9);
    CHECK(measureOf(M, "stair_hole_count") == 2);
    // the whole stair is open: the hole as long as the stair's run
    CHECK(h.m_max.y - h.m_min.y > 10);
}

TEST(below74c8_court_lightwells_levels)
{
    Box b{20, 12, 5};
    Made M = build({op(R"({"op": "below_grade", "storeys": 2, "level_height": 5, "lightwells": 3, "stair_hole": {"where": "back", "width": 4},
                         "sunken_court": {"where": "front", "length": 14, "width": 9, "depth": 4.5}})")},
                   1, b);
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(allClosed(M));
    CHECK(countOf(M, "below_floor") >= 3);  // two levels and the court's
    CHECK(countOf(M, "below_wall") == 2);
    CHECK(countOf(M, "below_lightwell") == 1 && countOf(M, "below_kerb") == 1);
    CHECK(said(M.B.moves, "sunken court 14 m x 9 m, 4.5 m down"));
    CHECK(said(M.B.moves, "3 lightwells"));
    bool ok = false;
    CHECK(std::fabs(measureOf(M, "below_grade_depth", &ok) - 10) < 1e-6 && ok);  // the second level's floor
    // the court is open: no ground over its middle, in front (south)
    const ON_BoundingBox c = boxOf(M, "below_court");
    CHECK(c.m_max.y < 0);
    CHECK(!groundAt(M, 0.5 * (c.m_min.x + c.m_max.x), 0.5 * (c.m_min.y + c.m_max.y)));
    CHECK(std::fabs(c.m_min.z + 4.9) < 1e-6);
}

TEST(below74c8_building_set_down)
{
    Box b{20, 12, 5};
    Made M = build({op(R"({"op": "below_grade", "sink": 1.2, "moat": 2})")}, 1, b);
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(said(M.B.moves, "set 1.2 m down"));
    CHECK(allClosed(M));
    double wallLow = 1e9;
    for (const auto& p : M.B.pieces)
        if (p.part != bld::Part::Site && p.part != bld::Part::Glass && p.brep) wallLow = std::min(wallLow, p.brep->BoundingBox().m_min.z);
    std::printf("    the building's foot %.3f\n", wallLow);
    CHECK(std::fabs(wallLow + 1.2) < 0.05);
    CHECK(!groundAt(M, -1, 6));  // the moat is open
    CHECK(groundAt(M, -4, 6));
    bool ok = false;
    CHECK(measureOf(M, "below_grade_depth", &ok) >= 1.2 - 1e-6 && ok);
    // its whole height: the roof a plaza level with the ground
    Made P = build({op(R"({"op": "below_grade", "sink": 15})")}, 1, b);
    dump(P.B);
    CHECK(said(P.B.moves, "roof a plaza"));
    double top = -1e9;
    for (const auto& p : P.B.pieces)
        if (p.part != bld::Part::Site && p.brep) top = std::max(top, p.brep->BoundingBox().m_max.z);
    std::printf("    plaza roof top %.3f\n", top);
    CHECK(top < 1.2);  // parapets at most stand over the plaza
}

TEST(below74c8_covers_each_kind)
{
    const char* kinds[] = {"canopy", "umbrella", "disc", "shell", "vault", "wavy_wall", "terraces"};
    for (const char* k : kinds) {
        for (const bool glass : {false, true}) {
            Json c = op(R"({"op": "entrance_cover"})");
            c.set("kind", Json::string(k));
            if (glass) c.set("enclosure", Json::string("glass"));
            Made M = build({op(R"({"op": "below_grade", "stair_hole": {"escalator": true}})"), c});
            CHECK(M.B.moveGaps.empty());
            if (!M.B.moveGaps.empty()) dump(M.B);
            CHECK(allClosed(M));
            int n = 0;
            const ON_BoundingBox cb = boxOf(M, "cover_", &n);
            CHECK(n >= 1);
            // over the hole (12 x 6 at the origin) and past it
            const bool over = cb.m_min.x <= 0 && cb.m_max.x >= 12 && cb.m_min.y <= 0 && cb.m_max.y >= 6;
            if (!over) std::printf("    %s: cover %.2f %.2f .. %.2f %.2f\n", k, cb.m_min.x, cb.m_min.y, cb.m_max.x, cb.m_max.y);
            CHECK(over);
            CHECK(cb.m_max.z > 1.5 && cb.m_max.z < 16);
            CHECK(cb.m_min.z > -0.6);  // standing on the ground (a shell's foot sunk its thickness)
            if (!glass) std::printf("    %s: %s\n", k, M.B.moves.back().c_str());
            // the ground reaches under the cover
            const ON_BoundingBox g = boxOf(M, "site_ground");
            CHECK(g.m_min.x <= cb.m_min.x && g.m_max.x >= cb.m_max.x && g.m_min.y <= cb.m_min.y && g.m_max.y >= cb.m_max.y);
        }
    }
    // over each of two holes; a second cover replaces the first
    Made T = build({op(R"({"op": "below_grade", "hall": "none", "stair_hole": {"where": "front", "count": 2}})"), op(R"({"op": "entrance_cover", "kind": "disc"})"),
                    op(R"({"op": "entrance_cover", "kind": "vault"})")});
    dump(T.B);
    CHECK(countOf(T, "cover_vault") == 2 && countOf(T, "cover_disc") == 0);
    CHECK(said(T.B.moves, "over each of the 2 holes"));
    // the umbrella canopy is 74C7's umbrella columns: shafts and heads
    Made U = build({op(R"({"op": "below_grade"})"), op(R"({"op": "entrance_cover", "kind": "canopy", "support": "umbrella"})")});
    CHECK(countOf(U, "cover_column") == 1 && countOf(U, "cover_canopy") == 1);
    CHECK(said(U.B.moves, "umbrella columns"));
}

TEST(below74c8_metres_and_millimetres)
{
    const std::vector<Json> moves = {op(R"({"op": "below_grade", "stair_hole": {"escalator": true}, "lightwells": 2})"), op(R"({"op": "entrance_cover", "kind": "shell"})")};
    Made M = build(moves, 1), K = build(moves, 1000);
    CHECK(M.B.moveGaps.empty() && K.B.moveGaps.empty());
    for (const char* k : {"site_ground", "below_stairs", "below_escalator", "below_roof", "below_floor", "cover_shell", "below_hole"}) {
        int a = 0, b = 0;
        const ON_BoundingBox x = boxOf(M, k, &a), y = boxOf(K, k, &b);
        CHECK(a == b && a > 0);
        const double e = std::max(x.m_min.DistanceTo(y.m_min), x.m_max.DistanceTo(y.m_max));
        if (e > 1e-4) std::printf("    %s differs by %.6f m\n", k, e);
        CHECK(e < 1e-4);
    }
    CHECK(M.B.moves == K.B.moves);
    CHECK(std::fabs(measureOf(M, "ground_open_share") - measureOf(K, "ground_open_share")) < 1e-6);
}

TEST(below74c8_site_elements_cut_into_the_ground)
{
    Box b{20, 12, 5};
    // a sunken ring and a path down into it, a pool: each cut into the ground, which reaches under them
    Made M = build({op(R"({"op": "sunken_ring", "diameter": 20, "sink": 1, "plot": 80})"), op(R"({"op": "procession_path", "aim": "ring", "length": 30, "plot": 80})"),
                    op(R"({"op": "reflecting_pool", "where": "back"})")},
                   1, b);
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    CHECK(countOf(M, "site_ground") == 1);
    CHECK(allClosed(M));
    const ON_BoundingBox r = boxOf(M, "site_ring"), g = boxOf(M, "site_ground"), p = boxOf(M, "site_pool");
    CHECK(g.m_min.y <= r.m_min.y && g.m_max.y >= p.m_max.y);
    const double cx = 0.5 * (r.m_min.x + r.m_max.x), cy = 0.5 * (r.m_min.y + r.m_max.y);
    CHECK(!groundAt(M, cx, cy));                                                           // the ring's floor is open
    CHECK(!groundAt(M, 0.5 * (p.m_min.x + p.m_max.x), 0.5 * (p.m_min.y + p.m_max.y)));  // the pool
    CHECK(groundAt(M, -3, 6));
    bool ok = false;
    CHECK(measureOf(M, "ground_open_share", &ok) > 0.05 && ok);
    // the 74C4 measures do not read the ground as a site element
    const double share = measureOf(M, "site_share", &ok);
    std::printf("    site_share %.2f\n", share);
    CHECK(ok && share < 4);
    // a name wall alone makes no ground; posts after a ring stand on it
    Made N = build({op(R"({"op": "name_wall"})")}, 1, b);
    CHECK(countOf(N, "site_ground") == 0);
}

TEST(below74c8_words_and_gaps)
{
    // a cover asked with no hole cuts the way down first (below_grade's defaults)
    Made A = build({op(R"({"op": "entrance_cover"})")});
    CHECK(A.B.moveGaps.empty());
    CHECK(said(A.B.moves, "a stair hole 12 m x 6 m") && said(A.B.moves, "a canopy"));
    CHECK(countOf(A, "below_hole") == 1);
    Made B = build({op(R"({"op": "below_grade"})"), op(R"({"op": "entrance_cover", "kind": "pyramid"})")});
    CHECK(said(B.B.moveGaps, "is no cover"));
    Made C = build({op(R"({"op": "below_grade", "stair_hole": {"where": "upstairs"}})")});
    CHECK(said(C.B.moveGaps, "is no place"));
    Made D = build({op(R"({"op": "below_grade", "stair_hole": {"length": 3}})")});
    CHECK(said(D.B.moves, "headroom") || said(D.B.moves, "long"));
    // the schema knows the ops and their keys
    CHECK(dm::paramsOf("below_grade") != nullptr && dm::paramsOf("entrance_cover") != nullptr && dm::paramsOf("ground_plane") != nullptr);
    bool listed = false;
    for (const auto& [n, w] : dm::measures()) listed = listed || n == "stair_hole_count";
    CHECK(listed);
}

TEST(below74c8_library_drafts_run)
{
    // drafts for the entries these ops unlock (data/design_moves is the library owner's; steps and checks proposed here)
    struct Draft {
        const char* text;
        Box box;
    };
    const Draft drafts[] = {
        {R"J({"id": "entrance-hole-canopy", "index": 101, "name": "A hole going down under one sign of a cover", "name_zh": "地面一个下行口加一个标志顶", "found_by": {"effect": ["地铁口上面一个圆盘雨棚", "a disc canopy over a stair going down"], "situation": ["地铁、轻轨、地下车站的出入口", "a metro entrance on a square or a street corner"], "problem": ["地铁口都是玻璃盒子，认不出", "metro entrances all look like glass boxes"]}, "applies": {"typology": ["pavilion", "public"], "storeys": [1, 1], "climate": ["any"], "site": ["urban", "street", "any"]}, "steps": [{"op": "below_grade", "depth": [5, 8], "stair_hole": {"escalator": {"one_of": [true, false]}}}, {"op": "entrance_cover", "kind": {"one_of": ["canopy", "disc", "shell", "vault", "wavy_wall", "terraces"]}, "overhang": [1, 2.5]}], "check": [{"measure": "stair_hole_count", "min": 1, "what": "a way down through the ground", "what_zh": "一个往下的口"}, {"measure": "kind_count", "kind": "cover_", "min": 1, "what": "one cover over it", "what_zh": "上面一个罩子"}, {"measure": "below_grade_depth", "min": 4.5, "what": "it goes a storey down", "what_zh": "往下一层"}], "status": "ready", "cases": [{"name": "Jahad Metro Plaza", "architects": "KA architecture studio", "year": 2023, "url": "https://www.archdaily.com/1033623/jahad-metro-plaza-ka-architecture-studio-mohammad-khavarian", "learned": "Two crossing brick vaults over the stair down."}]})J",
         Box{12, 6, 4}},
        {R"J({"id": "walkable-terraced-roof", "index": 102, "name": "Planted terraces one walks up", "name_zh": "可以走上去的种植台地", "found_by": {"effect": ["几块种植台地层层叠起", "planted terraces you can walk up"], "situation": ["绿地里的车站", "a station in a park"], "problem": ["地面上不要大体量", "no big mass on the ground"]}, "applies": {"typology": ["pavilion", "public"], "storeys": [1, 1], "climate": ["any"], "site": ["any"]}, "steps": [{"op": "below_grade", "stair_hole": {"width": [5, 8]}}, {"op": "entrance_cover", "kind": "terraces", "tiers": [3, 5], "rise": [0.5, 1.2], "tread": [1.5, 3]}], "check": [{"measure": "kind_count", "kind": "cover_planting", "min": 1, "what": "planted terraces", "what_zh": "种植台地"}, {"measure": "stair_hole_count", "min": 1, "what": "a way down through them", "what_zh": "台地里一个下行口"}], "status": "ready", "cases": [{"name": "South Sanlin Station", "architects": "TJAD Original Design Studio", "year": 2024, "url": "https://www.archdaily.com/1027512/south-sanlin-station-of-shanghai-airport-link-tjad-original-design-studio", "learned": "Planted terraces you can walk up, a sunken hall below."}]})J",
         Box{12, 6, 4}},
        {R"J({"id": "sunken-hall", "index": 47, "name": "A hall set into the ground", "name_zh": "下沉的厅", "found_by": {"effect": ["房子压进地里一截", "a hall set down into the ground"], "situation": ["纪念馆、山地酒店", "a memorial hall"], "problem": ["建筑不该冒出地面", "the building should not stand up"]}, "applies": {"typology": ["pavilion", "low", "public"], "storeys": [1, 2], "climate": ["any"], "site": ["any"]}, "steps": [{"op": "below_grade", "sink": [0.6, 1.5], "moat": [1.5, 3]}], "check": [{"measure": "below_grade_depth", "min": 0.5, "what": "its floor under the ground", "what_zh": "地面在室外地坪以下"}, {"measure": "ground_open_share", "min": 0.05, "what": "the ground open round it", "what_zh": "四周地面敞开下沉"}], "status": "ready", "cases": [{"name": "Australian War Memorial Southern Entrance", "architects": "Studio SC", "year": 2025, "url": "https://www.archdaily.com/", "learned": "An entrance hall set below the forecourt."}]})J",
         Box{20, 12, 5}},
    };
    int runs = 0, passed = 0;
    for (const Draft& d : drafts) {
        std::string why;
        auto e = dn::json::parse(d.text, &why);
        CHECK(e.has_value());
        if (!e) {
            std::printf("    %s\n", why.c_str());
            continue;
        }
        const std::string id = e->str("id");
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
            const bld::Building B = bld::build(inputOf(1, d.box), rules, 1e-6);
            ++runs;
            bool all = B.moveGaps.empty();
            for (const auto& c : dm::checks(*e, B, {massOf(1, d.box)}, 1)) {
                if (!c.pass) std::printf("    %s seed %d: %s %.3f %s\n", id.c_str(), seed, c.measure.c_str(), c.value, c.miss.c_str());
                all = all && c.pass;
            }
            for (const auto& g : B.moveGaps) std::printf("    %s seed %d gap: %s\n", id.c_str(), seed, g.c_str());
            passed += all ? 1 : 0;
        }
    }
    std::printf("    drafts: %d of %d runs pass every check\n", passed, runs);
    CHECK(runs == 30 && passed == runs);
}
