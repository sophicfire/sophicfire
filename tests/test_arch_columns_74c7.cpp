// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C7 (docs/commands/batch74_design_moves_library.md "74C7"): column kinds and the column forest. Each kind
// (straight, flared round and square, umbrella square and round, branching, arched) is made of closed solids, its shaft
// a column on its own, standing on the floor and meeting the roof (an umbrella's rim is the roof); heads stay in their
// own cells (touching only where asked); a forest on a 100 m terminal plan with bays up to 36 m; the style's column
// layer runs a forest alone, a wrong word is a gap; the columns the building had (open sides, a thin roof) go; levels
// ground stands mushroom columns under the first floor; metres and millimetres alike; the measures capital_span and
// shaped_columns; the round-3 draft this op unlocks runs with every seed and passes its checks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <string>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ColumnKinds.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
namespace af = dn::arch::fit;
namespace col = dn::arch::columns;
using Json = dn::json::Value;

namespace {

bld::Input hallInput(double unit, double w, double d, double h)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(w * unit, 0), bld::Pt(w * unit, d * unit), bld::Pt(0, d * unit)};
    in.height = h * unit;
    return in;
}

std::shared_ptr<const ON_Geometry> massOf(double unit, double w, double d, double h)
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
    double unit = 1, w = 0, d = 0, h = 0;
};

// The neutral public hall (w x d, h high, storeys) with these moves (and style fields set), in metres or millimetres.
Made build(const std::vector<Json>& moves, double unit = 1, double w = 24, double d = 12, double h = 6, const std::string& window = "open", int storeys = 1,
           const std::vector<std::pair<std::string, Json>>& layer = {})
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    for (const Json& m : moves) {
        CHECK(mv::withMove(style, m, withIt, why));
        style = withIt;
    }
    if (!layer.empty()) {
        Json l = Json::object();
        for (const auto& [k, v] : layer) l.set(k, v);
        style.set("column", l);
    }
    bld::Rules r;
    r.unit = unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    r.function = "public";
    r.storeys = storeys;
    if (!window.empty()) r.window = window;
    if (moves.empty() && layer.empty()) r.moves = nullptr;
    Made out;
    out.unit = unit, out.w = w, out.d = d, out.h = h;
    out.B = bld::build(hallInput(unit, w, d, h), r, 1e-6 * unit);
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

// A brep's tight box (a rational surface's control points reach past it).
ON_BoundingBox tight(const ON_Brep& b)
{
    ON_BoundingBox bb;
    b.GetTightBoundingBox(bb);
    return bb;
}

// The connected solids of the pieces of this part and kind, each one's tight box (model units).
std::vector<ON_BoundingBox> solids(const Made& M, bld::Part part, const std::string& kind, bool* allClosed = nullptr)
{
    std::vector<ON_BoundingBox> out;
    if (allClosed) *allClosed = true;
    for (const auto& p : M.B.pieces) {
        if (p.part != part || p.kind != kind || !p.brep) continue;
        if (allClosed && !col::closedSolids(*p.brep)) *allClosed = false;
        ON_SimpleArray<ON_Brep*> parts;
        ON_Brep copy(*p.brep);
        if (copy.GetConnectedComponents(parts, false) == 0) out.push_back(tight(*p.brep));  // one solid
        for (int i = 0; i < parts.Count(); ++i) {
            out.push_back(tight(*parts[i]));
            delete parts[i];
        }
    }
    return out;
}

af::Building fitOf(const Made& M)
{
    af::Building b;
    b.metre = M.unit;
    b.tol = 1e-6 * M.unit;
    b.masses = {massOf(M.unit, M.w, M.d, M.h)};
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

double roofUnderside(const Made& M) { return M.B.storeys.back().z + M.B.storeys.back().height; }

struct KindCase {
    const char* name;
    std::vector<std::pair<const char*, Json>> fields;
    bld::Part headPart;
    const char* headKind;
};

std::vector<KindCase> kindCases()
{
    return {
        {"straight", {{"kind", str("straight")}}, bld::Part::Wall, ""},
        {"flared round", {{"kind", str("flared")}}, bld::Part::Wall, "capital"},
        {"flared square (trumpet)", {{"kind", str("flared")}, {"shape", str("square")}, {"capital", num(0.6)}, {"capital_depth", num(2.5)}}, bld::Part::Wall, "capital"},
        {"umbrella square", {{"kind", str("umbrella")}}, bld::Part::Roof, "umbrella"},
        {"umbrella round, gaps", {{"kind", str("umbrella")}, {"shape", str("round")}, {"gap", num(1.2)}}, bld::Part::Roof, "umbrella"},
        {"branching", {{"kind", str("branching")}, {"branches", num(4)}}, bld::Part::Wall, "capital"},
        {"branching 6", {{"kind", str("branching")}, {"branches", num(6)}}, bld::Part::Wall, "capital"},
        {"arched", {{"kind", str("arched")}}, bld::Part::Wall, "arch"},
    };
}

}  // namespace

TEST(arch74c7_each_kind_closed_meets_the_roof)
{
    for (double unit : {1.0, 1000.0})
        for (const KindCase& k : kindCases()) {
            std::vector<std::pair<const char*, Json>> f = k.fields;
            Json m = moveOf("column_forest", {{"bay", num(6)}});
            for (const auto& [key, v] : f) m.set(key, v);
            Made M = build({m}, unit);
            if (!M.B.moveGaps.empty()) dump(M.B);
            CHECK(M.B.ok && M.B.moveGaps.empty());
            CHECK(said(M.B.moves, "columns ("));
            bool closed = false;
            const auto shafts = solids(M, bld::Part::Wall, "column", &closed);
            CHECK(closed);
            CHECK(shafts.size() >= 4);
            const double floor = (M.B.storeys.front().z) / unit, roof = roofUnderside(M) / unit;
            const bool umbrella = std::string(k.headKind) == "umbrella";
            // shafts stand on the floor (its slab's top), all alike
            for (const auto& b : shafts) {
                CHECK(b.m_min.z / unit >= floor - 1e-6 && b.m_min.z / unit <= floor + 0.6);
                CHECK(std::fabs(b.m_min.z - shafts.front().m_min.z) < 1e-6 * unit);
            }
            // the head meets the roof's underside (an umbrella's rim is the roof's top), or the shaft does
            double top = 0;
            if (*k.headKind) {
                bool hc = false;
                const auto heads = solids(M, k.headPart, k.headKind, &hc);
                CHECK(hc);
                CHECK(!heads.empty());
                for (const auto& b : heads) top = std::max(top, b.m_max.z / unit);
                // every head stays within its column's cell (touching at most): the cell from the shafts' spacing
                if (std::string(k.headKind) != "arch") {
                    double su = 1e300, sv = 1e300;
                    for (size_t i = 0; i < shafts.size(); ++i)
                        for (size_t j = 0; j < shafts.size(); ++j) {
                            if (i == j) continue;
                            const ON_3dPoint a = shafts[i].Center(), c = shafts[j].Center();
                            if (std::fabs(a.y - c.y) < 1e-6 * unit && std::fabs(a.x - c.x) > 1e-6 * unit) su = std::min(su, std::fabs(a.x - c.x));
                            if (std::fabs(a.x - c.x) < 1e-6 * unit && std::fabs(a.y - c.y) > 1e-6 * unit) sv = std::min(sv, std::fabs(a.y - c.y));
                        }
                    int out = 0;
                    for (const auto& b : heads) {
                        const ON_3dPoint hc3 = b.Center();
                        const ON_BoundingBox* near = nullptr;
                        double best = 1e300;
                        for (const auto& s : shafts) {
                            const double dd = std::hypot(s.Center().x - hc3.x, s.Center().y - hc3.y);
                            if (dd < best) best = dd, near = &s;
                        }
                        const ON_3dPoint c = near->Center();
                        const double e = 1e-6 * unit;
                        if (b.m_min.x < c.x - su / 2 - e || b.m_max.x > c.x + su / 2 + e || b.m_min.y < c.y - sv / 2 - e || b.m_max.y > c.y + sv / 2 + e) ++out;
                    }
                    if (out) std::printf("    %s unit %g: %d heads past their cells (%.2f x %.2f)\n", k.name, unit, out, su / unit, sv / unit);
                    CHECK(out == 0);
                }
            } else
                for (const auto& b : shafts) top = std::max(top, b.m_max.z / unit);
            // an umbrella's rim at the roof slab's top; arms' ends a little into the slab
            const double lo = umbrella ? roof + 0.05 : roof - 1e-6, hi = umbrella ? roof + 0.6 : roof + 0.25;
            if (top < lo || top > hi) std::printf("    %s unit %g: top %.3f, roof %.3f\n", k.name, unit, top, roof);
            CHECK(top >= lo && top <= hi);
            // nothing else stands as a column; the shafts count as columns
            if (measureOf(M, "columns") != double(shafts.size())) std::printf("    %s unit %g: columns %g of %zu\n", k.name, unit, measureOf(M, "columns"), shafts.size());
            CHECK(measureOf(M, "columns") == double(shafts.size()));
        }
}

TEST(arch74c7_metres_and_millimetres_alike)
{
    for (const KindCase& k : kindCases()) {
        Json m = moveOf("column_forest", {{"bay", num(6)}});
        for (const auto& [key, v] : k.fields) m.set(key, v);
        Made a = build({m}, 1), b = build({m}, 1000);
        const auto sa = solids(a, bld::Part::Wall, "column"), sb = solids(b, bld::Part::Wall, "column");
        CHECK(sa.size() == sb.size());
        for (size_t i = 0; i < std::min(sa.size(), sb.size()); ++i) CHECK(sa[i].m_min.DistanceTo(sb[i].m_min / 1000) < 1e-6 && sa[i].m_max.DistanceTo(sb[i].m_max / 1000) < 1e-6);
        if (*k.headKind) {
            const auto ha = solids(a, k.headPart, k.headKind), hb = solids(b, k.headPart, k.headKind);
            CHECK(ha.size() == hb.size());
            for (size_t i = 0; i < std::min(ha.size(), hb.size()); ++i) {
                if (ha[i].m_max.DistanceTo(hb[i].m_max / 1000) >= 0.1) std::printf("    %s head %zu: %.4f %.4f %.4f / %.4f %.4f %.4f\n", k.name, i, ha[i].m_max.x, ha[i].m_max.y, ha[i].m_max.z, hb[i].m_max.x / 1000, hb[i].m_max.y / 1000, hb[i].m_max.z / 1000);
                CHECK(ha[i].m_max.DistanceTo(hb[i].m_max / 1000) < 0.1);  // a tilted arm's tight box is found to a tolerance that scales with the unit
            }
        }
        if (a.B.moves != b.B.moves) dump(a.B), dump(b.B);
        CHECK(a.B.moves == b.B.moves);
    }
}

TEST(arch74c7_forest_on_a_terminal_plan)
{
    // 100 x 36 m, one storey 9 m: the grid from the bay, bays to 36 m (Techo), heads in proportion
    struct Case {
        const char* kind;
        double bay;
        int cols;
        int rows;
    };
    for (const Case& c : {Case{"flared", 12, 8, 3}, Case{"umbrella", 18, 6, 2}, Case{"arched", 36, 3, 1}, Case{"branching", 12, 8, 3}, Case{"straight", 9, 11, 4}}) {
        Made M = build({moveOf("column_forest", {{"kind", str(c.kind)}, {"bay", num(c.bay)}})}, 1, 100, 36, 9);
        dump(M.B);
        CHECK(M.B.moveGaps.empty());
        const auto shafts = solids(M, bld::Part::Wall, "column");
        const int want = std::string(c.kind) == "arched" ? (c.cols + 1) * (c.rows + 1) : c.cols * c.rows;
        if (int(shafts.size()) != want) std::printf("    %s: %zu columns, want %d\n", c.kind, shafts.size(), want);
        CHECK(int(shafts.size()) == want);
        for (const auto& b : shafts) CHECK(b.m_min.x >= -1e-6 && b.m_max.x <= 100 + 1e-6 && b.m_min.y >= -1e-6 && b.m_max.y <= 36 + 1e-6);
        bool ok = false;
        const double span = measureOf(M, "capital_span", &ok), shaped = measureOf(M, "shaped_columns");
        std::printf("    %s bay %g: capital_span %.2f, shaped %.2f, columns %g\n", c.kind, c.bay, span, shaped, measureOf(M, "columns"));
        CHECK(ok);
        if (std::string(c.kind) == "straight") CHECK(span < 0.1 && shaped == 0);
        else CHECK(shaped == 1);
        if (std::string(c.kind) == "flared") CHECK(span > 0.3 && span < 0.55);
        if (std::string(c.kind) == "umbrella") CHECK(span > 0.95);
        if (std::string(c.kind) == "arched") CHECK(span > 0.9);
        if (std::string(c.kind) == "branching") CHECK(span > 0.5 && span < 0.95);
        // a roof slab out past the plan except over umbrellas
        bool slab = false;
        for (const auto& p : M.B.pieces)
            if (p.part == bld::Part::Roof && p.kind == "roof slab" && p.brep) slab = slab || p.brep->BoundingBox().m_min.x < -0.2;
        CHECK(slab == (std::string(c.kind) != "umbrella"));
    }
}

TEST(arch74c7_style_layer_words_and_levels)
{
    // the style's column layer alone stands the forest; straight does nothing
    Made L = build({}, 1, 24, 12, 6, "open", 1, {{"kind", str("umbrella")}, {"bay", num(8)}});
    dump(L.B);
    CHECK(L.B.moveGaps.empty() && said(L.B.moves, "umbrella columns"));
    Made S = build({}, 1, 24, 12, 6, "open", 1, {{"kind", str("straight")}});
    CHECK(!said(S.B.moves, "columns ("));
    // a forest in the moves and a column layer: one forest, the move's values over the layer's
    Made Both = build({moveOf("column_forest", {{"kind", str("branching")}})}, 1, 24, 12, 6, "open", 1, {{"kind", str("umbrella")}, {"bay", num(6)}});
    int forests = 0;
    for (const auto& l : Both.B.moves) forests += l.find("columns (") != std::string::npos;
    CHECK(forests == 1 && said(Both.B.moves, "branching columns") && said(Both.B.moves, "on a 6 m x 6 m grid"));
    // wrong words are gaps
    Made W = build({moveOf("column_forest", {{"kind", str("spiral")}})});
    CHECK(said(W.B.moveGaps, "kind is straight, flared"));
    Made V = build({moveOf("column_forest", {{"levels", str("top")}})});
    CHECK(said(V.B.moveGaps, "levels is all"));
    // words in Chinese and the case words
    col::Kind k;
    CHECK(col::readKind("蘑菇", k) && k == col::Kind::Flared);
    CHECK(col::readKind("Trumpet", k) && k == col::Kind::Flared);
    CHECK(col::readKind("tree", k) && k == col::Kind::Branching);
    CHECK(col::readKind("four_arches", k) && k == col::Kind::Arched);
    CHECK(!col::readKind("twisted", k));
    // two storeys, levels ground: mushroom columns under the first floor, the building's roof kept
    Made G = build({moveOf("column_forest", {{"kind", str("flared")}, {"levels", str("ground")}})}, 1, 24, 12, 8, "", 2);
    dump(G.B);
    CHECK(G.B.moveGaps.empty() && said(G.B.moves, "under the first floor"));
    double top = 0;
    for (const auto& b : solids(G, bld::Part::Wall, "capital")) top = std::max(top, b.m_max.z);
    CHECK(std::fabs(top - G.B.storeys[1].z) < 1e-6);
    bool roof = false;
    for (const auto& p : G.B.pieces) roof = roof || (p.part == bld::Part::Roof && p.kind != "roof slab");
    CHECK(roof);
    // two storeys to the roof: one tall hall (the floor between goes), or through the floor when kept
    Made T = build({moveOf("column_forest")}, 1, 24, 12, 8, "", 2);
    CHECK(said(T.B.moves, "1 floor between taken out"));
    int midSlabs = 0;
    const double roofZ = T.B.storeys.back().z + T.B.storeys.back().height;
    for (const auto& p : T.B.pieces)
        if (p.part == bld::Part::Slab && p.brep && p.brep->BoundingBox().m_min.z > 1 && p.brep->BoundingBox().m_min.z < roofZ - 0.1) ++midSlabs;
    CHECK(midSlabs == 0);
    Made K = build({moveOf("column_forest", {{"floors", str("keep")}})}, 1, 24, 12, 8, "", 2);
    CHECK(said(K.B.moves, "through 1 floor"));
}

TEST(arch74c7_with_open_sides_and_a_thin_roof)
{
    // a market: open all round, a thin roof slab on its own columns, then the forest: the old columns go, one set stands
    Made M = build({moveOf("thin_roof_slab", {{"overhang", num(2.5)}}), moveOf("column_forest", {{"kind", str("flared")}, {"bay", num(6)}})}, 1, 24, 12, 6, "open");
    dump(M.B);
    CHECK(M.B.moveGaps.empty());
    int pieces = 0;
    for (const auto& p : M.B.pieces) pieces += p.part == bld::Part::Wall && p.kind == "column";
    CHECK(pieces == 1);
    CHECK(measureOf(M, "open_sides") == 4);
    CHECK(measureOf(M, "columns") == 8);  // 4 x 2 on a 6 m grid
    bool slab = false;  // the thin roof's slab stays over the forest
    for (const auto& p : M.B.pieces) slab = slab || (p.part == bld::Part::Roof && p.kind == "roof slab");
    CHECK(slab);
    // umbrellas over an open hall: the roof is the canopies
    Made U = build({moveOf("column_forest", {{"kind", str("umbrella")}, {"bay", num(6)}})}, 1, 24, 12, 6, "open");
    bool other = false;
    for (const auto& p : U.B.pieces) other = other || (p.part == bld::Part::Roof && p.kind != "umbrella");
    CHECK(!other);
    CHECK(measureOf(U, "open_sides") == 4);
    CHECK(measureOf(U, "capital_span") > 0.95);
}

TEST(arch74c7_library_draft_runs)
{
    // the round-3 draft flared-columns (index 57) with the steps this card proposes: one kind a run, on a terminal
    const char* const draft =
        R"J({"id": "flared-columns", "index": 57, "name": "Columns that open at the head, in a grid", "name_zh": "柱头张开的柱子成柱林", "what": "Columns whose heads open out (a mushroom, a trumpet, an umbrella, branches or arches) repeated on a grid under one roof.", "what_zh": "柱头张开成圆盘、喇叭、伞、分叉或拱，按格子重复，撑起一片大屋面。", "found_by": {"effect": ["柱子顶上张开像蘑菇或伞", "一片柱林撑着大屋顶", "檐口一排拱", "columns opening out like trees or umbrellas", "a forest of columns under one big roof"], "situation": ["航站楼、长途汽车站、地铁枢纽", "清真寺礼拜厅、禅堂", "an airport or station hall", "a prayer hall"], "problem": ["大跨少柱", "柱子要有样子", "a wide span with few columns", "the structure should be the look"]}, "applies": {"typology": ["long", "public", "pavilion"], "storeys": [1, 3], "climate": ["any"], "site": ["any", "urban"]}, "steps": [{"set": {"composition.window": {"one_of": ["open", "curtain"]}}}, {"op": "column_forest", "kind": {"one_of": ["flared", "umbrella", "branching", "arched"]}, "bay": [10, 18], "shaft": [0.5, 0.9], "capital": [0.35, 0.55], "overhang": [1.5, 4], "fit": {"bay": {"of": "short", "share": [0.28, 0.38], "min": 6, "max": 18}}}], "check": [{"measure": "columns", "min": 8, "what": "a grid of columns carries the roof", "what_zh": "一格格的柱子撑着屋顶"}, {"measure": "shaped_columns", "min": 0.9, "what": "the columns open out at the head", "what_zh": "柱头张开"}, {"measure": "capital_span", "min": 0.25, "what": "the heads are a good part of the bay", "what_zh": "柱头占柱距的一大块"}], "status": "ready", "cases": [{"name": "Techo International Airport", "architects": "Foster + Partners", "year": 2025, "url": "https://www.archdaily.com/1035264/techo-international-airport-cambodia-foster-plus-partners", "learned": "Each column opens into four arches; the units join into one vaulted roof, the eave a row of pointed arches."}]})J";
    std::string why;
    auto e = dn::json::parse(draft, &why);
    CHECK(e.has_value());
    if (!e) return;
    const auto problems = dm::validate(*e, {"flared-columns"});
    for (const auto& p : problems) std::printf("    %s\n", p.c_str());
    CHECK(problems.empty());
    int runs = 0, passed = 0;
    std::set<std::string> kinds;
    // a terminal, a station hall in one storey and in three (74I's trial box), a market, a mosque's prayer hall
    struct Plan {
        double w, d, h;
        int storeys;
    };
    for (const Plan& pl : {Plan{100, 36, 9, 1}, Plan{80, 30, 10, 1}, Plan{80, 30, 10, 3}, Plan{40, 24, 8, 1}, Plan{30, 24, 7, 1}})
    for (int seed = 1; seed <= 10; ++seed) {
        dm::MassSize size;
        size.longSide = std::max(pl.w, pl.d), size.shortSide = std::min(pl.w, pl.d), size.height = pl.h;
        const dm::Resolved r = dm::resolve(*e, seed, Json(), size);  // the bay sized to the plan (fit)
        CHECK(r.ok);
        Json base, style;
        CHECK(st::resolve("neutral", base, why));
        CHECK(dm::applyTo(base, r, style, why));
        bld::Rules rules;
        rules.detail = "simple";
        rules.units = "off";
        st::toRules(style, rules, [](const std::string&) { return false; });
        rules.function = "public";
        rules.storeys = pl.storeys;
        const bld::Building B = bld::build(hallInput(1, pl.w, pl.d, pl.h), rules, 1e-6);
        ++runs;
        bool all = B.moveGaps.empty();
        for (const auto& l : B.moves)
            for (const char* k : {"flared", "umbrella", "branching", "arched"})
                if (l.find(std::string(k) + " columns") != std::string::npos) kinds.insert(k);
        for (const auto& c : dm::checks(*e, B, {massOf(1, pl.w, pl.d, pl.h)}, 1)) {
            if (!c.pass) {
                std::printf("    %g x %g x %g/%d seed %d: %s %.3f %s\n", pl.w, pl.d, pl.h, pl.storeys, seed, c.measure.c_str(), c.value, c.miss.c_str());
                dump(B);
            }
            all = all && c.pass;
        }
        for (const auto& g : B.moveGaps) std::printf("    seed %d gap: %s\n", seed, g.c_str());
        passed += all ? 1 : 0;
    }
    std::printf("    draft: %d of %d runs pass every check, %zu kinds drawn\n", passed, runs, kinds.size());
    CHECK(runs == 50 && passed == runs);
    CHECK(kinds.size() >= 3);
}

TEST(arch74c7_schema_and_library)
{
    const mv::Info* in = mv::info("column_forest");
    CHECK(in && in->group == "roof" && in->stage == "building");
    CHECK(in && in->params.find("bay 3-40 m") != std::string::npos);
    // the proportion's bay reaches 40 m, the column layer is a layer
    bool found = false;
    for (const auto& [name, zh] : st::layers()) found = found || name == "column";
    CHECK(found);
}
