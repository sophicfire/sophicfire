// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74G (docs/commands/batch74_design_moves_library.md "74G 完成"): the architecture quality leftovers. Each test
// fails on the code before its fix: arched and pointed openings cut as arches (not rectangles with a niche look); the
// Chinese, Japanese and Korean roofs' slopes sag (举折) instead of being one plane; a style's house roof on a tower made
// a hip; domes in their own material; the roof edge's parts and the entrance canopy grow with a large building.
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/BuildingShape.h"
#include "core/arch/Roof.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
namespace bld = dn::arch::building;
namespace rf = dn::arch::roof;
using Json = dn::json::Value;

namespace {

double measureOf(const af::Building& b, const std::string& name, bool* ok = nullptr)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) {
            if (ok) *ok = true;
            return v;
        }
    if (ok) *ok = false;
    return -1;
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// The pitches (degrees) of the up-facing sloped faces of a building's roof (its Roof pieces of kind "roof": the roof
// itself, not its dressing).
std::pair<double, double> roofPitchRange(const bld::Building& b)
{
    double lo = 90, hi = 0;
    for (const auto& p : b.pieces) {
        if (p.part != bld::Part::Roof || p.kind != "roof" || !p.brep) continue;
        // Not near the roof's corners: a Chinese eave turns up there (roof::Params::cornerLift, up to 4.2 m along the
        // eaves), its strips pitched otherwise whether the slopes sag or not.
        const ON_BoundingBox box = p.brep->BoundingBox();
        for (int fi = 0; fi < p.brep->m_F.Count(); ++fi) {
            const ON_BrepFace& f = p.brep->m_F[fi];
            const ON_3dPoint c = f.BoundingBox().Center();
            bool nearCorner = false;
            for (double x : {box.m_min.x, box.m_max.x})
                for (double y : {box.m_min.y, box.m_max.y}) nearCorner = nearCorner || std::hypot(c.x - x, c.y - y) < 4.5;
            if (nearCorner) continue;
            ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
            if (f.m_bRev) n = -n;
            if (!n.Unitize() || n.z < 0.2 || n.z > 0.9995) continue;  // sloped and facing up
            const double a = std::acos(std::clamp(n.z, -1.0, 1.0)) * 180 / ON_PI;
            lo = std::min(lo, a), hi = std::max(hi, a);
        }
    }
    return {lo, hi};
}

// A style (an id or a style written as JSON) built straight by Building Rules on a footprint (metres), its pieces kept.
bld::Building buildStyle(const std::string& style, const std::vector<ON_2dPoint>& outer, int storeys, const std::vector<std::vector<ON_2dPoint>>& holes = {},
                         const std::function<void(bld::Rules&)>& tweak = {})
{
    Json s;
    std::string why;
    CHECK(st::resolve(style, s, why));
    bld::Rules r;
    st::toRules(s, r, [](const std::string&) { return false; });
    r.unit = 1;
    if (tweak) tweak(r);
    bld::Input in;
    in.footprint.outer = outer;
    for (const auto& h : holes) in.footprint.holes.push_back(h);
    in.storeys = storeys;
    return bld::build(in, r, 0.001);
}
const std::vector<ON_2dPoint> kHouse = {ON_2dPoint(0, 0), ON_2dPoint(16, 0), ON_2dPoint(16, 12), ON_2dPoint(0, 12)};

}  // namespace

// G1: the style's arched heads. Gothic windows are pointed holes in the wall, Romanesque and Renaissance ones round,
// a loft's segmental; Mannerist keeps square heads (its own reading against the Renaissance); a style without an arch
// keeps rectangles.
TEST(arch74g_arched_openings_follow_the_style)
{
    struct Want {
        const char* id;
        double arched, pointed;  // least share (a negative: at most -share)
    };
    const Want wants[] = {{"gothic", 0.5, 0.5}, {"gothic-early", 0.6, 0.6}, {"romanesque", 0.6, -0.05}, {"renaissance", 0.6, -0.05},
                          {"persian", 0.4, 0.4}, {"victorian", 0.4, -0.05}, {"yaodong", 0.3, -0.05}, {"mannerist", -0.05, -0.05}, {"georgian", -0.05, -0.05}};
    for (const Want& w : wants) {
        const pv::Tile t = pv::makeTile(w.id, "house", "full");
        CHECK(t.ok);
        bool ok = false;
        const double a = measureOf(t.building, "arched_openings", &ok);
        CHECK(ok);
        const double p = measureOf(t.building, "pointed_openings");
        std::printf("  %s: arched %.2f pointed %.2f\n", w.id, a, p);
        if (w.arched >= 0) CHECK(a >= w.arched);
        else CHECK(a <= -w.arched);
        if (w.pointed >= 0) CHECK(p >= w.pointed);
        else CHECK(p <= -w.pointed);
    }
}

// G1: in simple detail too (the previews), and the measure reads a building with no holes as not made.
TEST(arch74g_arched_openings_simple_detail)
{
    const pv::Tile t = pv::makeTile("gothic", "slab", "simple");
    CHECK(t.ok);
    CHECK(measureOf(t.building, "pointed_openings") >= 0.6);
    // A wrong word is refused with the words it takes.
    Json s;
    std::string why;
    CHECK(st::resolve("gothic", s, why));
    bld::Rules r;
    st::toRules(s, r, [](const std::string&) { return false; });
    CHECK(r.comp.windowArch == "pointed");
    r.comp.windowArch = "lancet-x";
    r.unit = 1;
    bld::Input in;
    in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(20, 0), ON_2dPoint(20, 12), ON_2dPoint(0, 12)};
    in.height = 9;
    const bld::Building b = bld::build(in, r, 0.001);
    CHECK(!b.ok);
    CHECK(contains(b.why, "Window Arch"));
}

// G2: 举折. A hip roof with curve: its slopes are steeper at the ridge than at the eaves (several planar strips), still a
// closed solid; without curve one pitch.
TEST(arch74g_roof_curve_sags)
{
    const std::vector<std::vector<ON_2dPoint>> plan = {{ON_2dPoint(0, 0), ON_2dPoint(20, 0), ON_2dPoint(20, 12), ON_2dPoint(0, 12)}};
    for (rf::Type type : {rf::Type::Hip, rf::Type::Gable, rf::Type::HipAndGable}) {
        rf::Params p;
        p.type = type, p.pitch = 30, p.overhang = 1.5, p.fascia = 0.2, p.wallTop = 6;
        const rf::Result straight = rf::build(plan, p, 0.001);
        CHECK(straight.ok && straight.closed);
        p.curve = 0.8;
        const rf::Result curved = rf::build(plan, p, 0.001);
        CHECK(curved.ok);
        CHECK(curved.closed);
        double lo = 90, hi = 0, slo = 90, shi = 0;
        for (const rf::Face& f : curved.faces)
            if (f.kind == rf::FaceKind::Slope) lo = std::min(lo, f.pitch), hi = std::max(hi, f.pitch);
        for (const rf::Face& f : straight.faces)
            if (f.kind == rf::FaceKind::Slope) slo = std::min(slo, f.pitch), shi = std::max(shi, f.pitch);
        std::printf("  type %d: straight %.1f-%.1f, curved %.1f-%.1f (%zu faces against %zu)\n", int(type), slo, shi, lo, hi, curved.faces.size(), straight.faces.size());
        CHECK(shi - slo < 0.5);
        CHECK(hi - lo > 12);
        CHECK(lo < 22 && hi > 38);
        CHECK(std::fabs(curved.topZ - straight.topZ) < 0.01 && std::fabs(curved.eaveZ - straight.eaveZ) < 0.01);
        CHECK(curved.volume < straight.volume);  // the slopes sag
    }
}

// G2: the styles that carry it: the official Qing hall's, the hanok's, Jiangnan's and the Japanese temple's roof pitches
// spread from the eaves to the ridge (one pitch before); the same style with curve 0 has one pitch.
TEST(arch74g_east_asian_roofs_curve)
{
    for (const char* id : {"qing-official", "hanok", "jiangnan", "japanese-temple"}) {
        const bld::Building b = buildStyle(id, kHouse, 1);
        CHECK(b.ok);
        const auto [lo, hi] = roofPitchRange(b);
        const bld::Building flat = buildStyle(id, kHouse, 1, {}, [](bld::Rules& r) { r.roofCurve = 0; });
        const auto [flo, fhi] = roofPitchRange(flat);
        std::printf("  %s: roof pitch %.1f-%.1f (straight %.1f-%.1f)\n", id, lo, hi, flo, fhi);
        CHECK(hi - lo > 8);
        CHECK(fhi - flo < 1);
    }
}

// G3: a style's gable, half-hip or shed roof over nine storeys or more is made a hip (a shed a flat roof), said; a roof
// set by hand is left as set; under nine storeys the style's roof stays.
TEST(arch74g_tall_building_roof)
{
    auto run = [](int storeys, const std::string& roof, bool byStyle) {
        bld::Rules r;
        r.unit = 1, r.roof = roof, r.roofByStyle = byStyle, r.detail = "simple";
        bld::Input in;
        in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(24, 0), ON_2dPoint(24, 18), ON_2dPoint(0, 18)};
        in.storeys = storeys, in.height = storeys * 3.3;
        return bld::build(in, r, 0.001);
    };
    auto said = [](const bld::Building& b) {
        for (const std::string& w : b.notes)
            if (contains(w, "tall building")) return true;
        return false;
    };
    const bld::Building tall = run(15, "gable", true);
    CHECK(tall.ok);
    CHECK(said(tall));
    const bld::Building low = run(4, "gable", true);
    CHECK(low.ok && !said(low));
    const bld::Building hand = run(15, "gable", false);
    CHECK(hand.ok && !said(hand));
    const bld::Building shed = run(12, "shed", true);
    CHECK(shed.ok && said(shed));
    // From the style: tudor on the tower.
    Json s;
    std::string why;
    CHECK(st::resolve("tudor", s, why));
    bld::Rules r;
    st::toRules(s, r, [](const std::string&) { return false; });
    CHECK(r.roofByStyle);
}

// G4: a dome in its own material: Persian's turquoise dome over a plastered flat roof (they were one colour); the dome a
// roof piece of its own kind.
TEST(arch74g_dome_has_its_own_material)
{
    Json s;
    std::string why;
    CHECK(st::resolve("persian", s, why));
    unsigned char roof[3], dome[3];
    CHECK(st::materialColour(s, "roof", roof));
    CHECK(st::materialColour(s, "dome", dome));
    CHECK(roof[0] != dome[0] || roof[1] != dome[1] || roof[2] != dome[2]);
    const bld::Building b = buildStyle("persian", kHouse, 2);
    CHECK(b.ok);
    bool found = false;
    for (const auto& p : b.pieces) found = found || (p.part == bld::Part::Roof && p.kind == "dome");
    CHECK(found);
}

// G5: the roof edge's coping and the entrance canopy grow with a large building (they thinned to a line on a big mass).
TEST(arch74g_details_grow_with_the_building)
{
    auto thickest = [](const bld::Building& b, const std::string& kind) {
        double t = 0;
        for (const auto& p : b.pieces) {
            if (p.kind != kind || !p.brep) continue;
            ON_BoundingBox bb;
            if (p.brep->GetTightBoundingBox(bb)) t = std::max(t, bb.m_max.z - bb.m_min.z);
        }
        return t;
    };
    auto run = [](double side, int storeys) {
        bld::Rules r;
        r.unit = 1, r.detail = "simple";
        r.edge.kind = "coping";
        r.entry.kind = "canopy";
        bld::Input in;
        in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(side, 0), ON_2dPoint(side, 0.6 * side), ON_2dPoint(0, 0.6 * side)};
        in.storeys = storeys, in.height = storeys * 3.5;
        return bld::build(in, r, 0.001);
    };
    const bld::Building small = run(24, 3), big = run(90, 16);
    CHECK(small.ok && big.ok);
    const double cs = thickest(small, "coping"), cb = thickest(big, "coping");
    const double ks = thickest(small, "entrance canopy"), kb = thickest(big, "entrance canopy");
    std::printf("  coping %.2f -> %.2f m, canopy %.2f -> %.2f m\n", cs, cb, ks, kb);
    CHECK(cs > 0 && cb >= 1.8 * cs);
    CHECK(ks > 0 && kb >= 1.8 * ks);
}

// G1 (L89 回廊方柱梁不是拱券): with the style's arched heads the court gallery's columns carry arches: the band over
// them reaches down between the columns (a flat beam was 0.45 m deep); a style without arches keeps the beam.
TEST(arch74g_cloister_gallery_arched)
{
    const std::vector<ON_2dPoint> outer = {ON_2dPoint(0, 0), ON_2dPoint(40, 0), ON_2dPoint(40, 40), ON_2dPoint(0, 40)};
    const std::vector<std::vector<ON_2dPoint>> court = {{ON_2dPoint(10, 10), ON_2dPoint(10, 30), ON_2dPoint(30, 30), ON_2dPoint(30, 10)}};
    auto band = [&](const char* id) {
        const bld::Building b = buildStyle(id, outer, 2, court, [](bld::Rules& r) { r.colonnade = "court", r.colonnadeDepth = 3.5; });
        CHECK(b.ok);
        ON_BoundingBox bb;
        for (const auto& p : b.pieces)
            if (p.part == bld::Part::Wall && p.kind == "beam" && p.brep) {
                ON_BoundingBox x;
                if (p.brep->GetTightBoundingBox(x)) bb.Union(x);
            }
        return bb.IsValid() ? bb.m_max.z - bb.m_min.z : 0.0;
    };
    const double arched = band("monastery-cloister"), flat = band("georgian");
    std::printf("  gallery band %.2f m deep (a square style %.2f)\n", arched, flat);
    CHECK(arched > 0.8);
    CHECK(flat > 0 && flat < 0.8);
}

// G7: a barrel vault and a butterfly roof over a rectangle (a closed solid each, the ends closed under them); a plan far
// from a rectangle gets a hip roof, said. The styles that use them: Zhu Pei's kiln vaults, Kahn's vaults (barrel),
// mid-century's butterfly.
TEST(arch74g_barrel_and_butterfly_roofs)
{
    auto run = [](const std::string& roof, bool lshape) {
        bld::Rules r;
        r.unit = 1, r.roof = roof, r.pitch = 40, r.detail = "simple";
        bld::Input in;
        if (lshape) in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(24, 0), ON_2dPoint(24, 8), ON_2dPoint(8, 8), ON_2dPoint(8, 20), ON_2dPoint(0, 20)};
        else in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(24, 0), ON_2dPoint(24, 10), ON_2dPoint(0, 10)};
        in.storeys = 2, in.height = 7;
        return bld::build(in, r, 0.001);
    };
    for (const char* kind : {"barrel", "butterfly"}) {
        const bld::Building b = run(kind, false);
        CHECK(b.ok);
        bool roofSolid = false, ends = false;
        double top = 0;
        for (const auto& p : b.pieces) {
            if (p.part == bld::Part::Roof && p.kind == "roof" && p.brep) {
                roofSolid = p.brep->IsSolid();
                ON_BoundingBox bb;
                if (p.brep->GetTightBoundingBox(bb)) top = bb.m_max.z;
            }
            if (p.part == bld::Part::Wall && p.kind == "gable" && p.brep && p.brep->m_F.Count() > 0) ends = true;
        }
        std::printf("  %s: solid %d, ends %d, top %.2f, height %.2f\n", kind, int(roofSolid), int(ends), top, b.height);
        CHECK(roofSolid);
        CHECK(ends);
        CHECK(top > 7.5);
        for (const std::string& w : b.warnings) CHECK(!contains(w, "no " + std::string(kind)));
        const bld::Building l = run(kind, true);
        CHECK(l.ok);
        bool said = false;
        for (const std::string& w : l.warnings) said = said || contains(w, "not near a rectangle");
        CHECK(said);
    }
    // The styles: Kahn's and Murcutt's vaults (their facets' pitch spread), mid-century's butterfly (two slopes, no
    // ridge: the roof's lowest line is in the middle).
    for (const char* id : {"louis-kahn", "glenn-murcutt"}) {
        const bld::Building b = buildStyle(id, {ON_2dPoint(0, 0), ON_2dPoint(30, 0), ON_2dPoint(30, 12), ON_2dPoint(0, 12)}, 2);
        CHECK(b.ok);
        const auto [lo, hi] = roofPitchRange(b);
        std::printf("  %s: roof pitch %.1f-%.1f\n", id, lo, hi);
        CHECK(hi - lo > 10);
    }
    const bld::Building mc = buildStyle("mid-century-modern", {ON_2dPoint(0, 0), ON_2dPoint(30, 0), ON_2dPoint(30, 12), ON_2dPoint(0, 12)}, 1);
    CHECK(mc.ok);
    bool butterfly = false;
    for (const auto& p : mc.pieces) butterfly = butterfly || (p.part == bld::Part::Wall && p.kind == "gable");
    CHECK(butterfly);
}

// G8: the round earth building's ring on a large plot is faceted a bay at a time (about 3.6 m of wall a facet, a window
// in each), no longer always 36 long facets.
TEST(arch74g_tulou_ring_facets)
{
    const double k = 1000;  // millimetres
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(72 * k, 0, 0), ON_3dPoint(72 * k, 72 * k, 0), ON_3dPoint(0, 72 * k, 0),
                             ON_3dPoint(0, 0, 12 * k), ON_3dPoint(72 * k, 0, 12 * k), ON_3dPoint(72 * k, 72 * k, 12 * k), ON_3dPoint(0, 72 * k, 12 * k)};
    const pv::Tile t = pv::makeTileOn("hakka-tulou", {std::shared_ptr<const ON_Geometry>(ON_BrepBox(c))}, k, "simple", false, nullptr, "regroup");
    CHECK(t.ok);
    int faces = 0;
    for (const auto& g : t.building.masses)
        if (const ON_Brep* b = ON_Brep::Cast(g.get())) faces = std::max(faces, b->m_F.Count());
    std::printf("  ring mass faces %d\n", faces);
    CHECK(faces > 2 * 36 + 2);
}

// G9: the stepped gable walls (horse-head walls): each step capped with a dark tile coping, its outer end raised (a
// roof piece riding on the gable walls), so white stepped walls read under dark caps and not as a saw's teeth.
TEST(arch74g_horse_head_walls_capped)
{
    const std::string style = R"({"id": "t74g", "parent": "neutral", "roof": {"type": "gable", "pitch": 28},
        "moves": {"ops": [{"op": "gable_walls", "shape": "stepped", "rise": 1.6}]}})";
    const bld::Building b = buildStyle(style, kHouse, 2);
    CHECK(b.ok);
    ON_BoundingBox gables, caps;
    for (const auto& p : b.pieces) {
        ON_BoundingBox bb;
        if (!p.brep || !p.brep->GetTightBoundingBox(bb)) continue;
        if (p.part == bld::Part::Wall && p.kind == "gable") gables.Union(bb);
        if (p.part == bld::Part::Wall && p.kind == "cap") caps.Union(bb);
    }
    CHECK(gables.IsValid());
    CHECK(caps.IsValid());
    CHECK(caps.m_max.z > gables.m_max.z);  // the caps ride on the walls' tops
}
