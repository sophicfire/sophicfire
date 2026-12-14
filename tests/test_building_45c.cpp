// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45C (docs/commands/procedural_architecture.md, 45C): buildings by rule. Storey counts and heights by function,
// parts per bay, attributes, closed solids, setbacks and terraces, pitched roofs, hand-made and tapered masses, a 45B
// block of buildings without failures, speed, and the node in a graph after 45B's nodes.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>

#include "core/Document.h"
#include "core/UrbanPlan.h"
#include "core/arch/BuildingRules.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Handles.h"
#include "core/nodes/InputSections.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelContent.h"
#include "testing.h"
#include "timing.h"

namespace bld = dn::arch::building;
namespace at = dn::nodes::attr;
using bld::Pt;
using bld::Region;
using bld::Ring;

namespace {

Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

int countParts(const bld::Building& B, bld::Part p, int storey = -1, const char* kind = nullptr)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == p && (storey < 0 || x.storey == storey) && (!kind || x.kind == kind)) ++n;
    return n;
}

const bld::Piece* piece(const bld::Building& B, bld::Part p, int storey, const char* kind = nullptr)
{
    for (const auto& x : B.pieces)
        if (x.part == p && x.storey == storey && (!kind || x.kind == kind)) return &x;
    return nullptr;
}

// Each closed shell of a multi-shell brep is closed: every edge has two trims.
bool closedShells(const ON_Brep& b)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() != 2) return false;
    return b.m_F.Count() > 0;
}

// A convex solid's faces all look away from its middle.
bool outward(const ON_Brep& b)
{
    const ON_3dPoint c = b.BoundingBox().Center();
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BrepFace& f = b.m_F[i];
        ON_3dPoint p;
        ON_3dVector n;
        if (!f.EvNormal(f.Domain(0).Mid(), f.Domain(1).Mid(), p, n)) return false;
        if (f.m_bRev) n = -n;
        if ((p - c) * n <= 0) return false;
    }
    return true;
}

// The (facade, bay) pairs glazed on a storey.
std::set<std::pair<int, int>> glazedBays(const bld::Building& B, int storey)
{
    std::set<std::pair<int, int>> s;
    if (const auto* g = piece(B, bld::Part::Glass, storey))
        for (const auto& f : g->faces) s.insert({f.facade, f.bay});
    return s;
}

}  // namespace

// A point tower: 18 storeys of homes on a 26 x 26 plan.
TEST(building_45c_point_tower)
{
    bld::Input in;
    in.footprint = rect(0, 0, 26, 26);
    in.storeys = 18;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
    r.function = "residential";
    const bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok);
    if (!B.ok) {
        std::printf("    %s\n", B.why.c_str());
        return;
    }
    CHECK(B.storeys.size() == 18);
    CHECK(near(B.storeys[0].height, 3.6, 1e-9));
    CHECK(near(B.storeys[1].height, 3.0, 1e-9));
    CHECK(near(B.storeys[17].height, 3.0, 1e-9));
    CHECK(near(B.storeys[5].z, 3.6 + 4 * 3.0, 1e-9));
    CHECK(near(B.height, 3.6 + 17 * 3.0 + 0.3, 1e-9));  // to the roof slab's top
    CHECK(near(B.gfa, 18 * 26 * 26, 1e-6));
    CHECK(B.cores == 1);
    // Every storey: a slab, walls, glass, frames, a core piece and a floor volume; balconies above the ground floor.
    for (int i = 0; i < 18; ++i) {
        CHECK(countParts(B, bld::Part::Slab, i) == 1);
        CHECK(countParts(B, bld::Part::Wall, i) == 1);
        CHECK(countParts(B, bld::Part::Core, i) == 1);
        CHECK(countParts(B, bld::Part::Floor, i) == 1);
        CHECK(countParts(B, bld::Part::Balcony, i) == (i > 0 ? 1 : 0));
    }
    CHECK(countParts(B, bld::Part::Roof, 18, "roof") == 1);
    CHECK(countParts(B, bld::Part::Roof, 18, "parapet") == 1);
    CHECK(countParts(B, bld::Part::Core, 18, "overrun") == 1);
    // Bays: 26 m / 3.6 m -> 7 bays a facade, 28 a storey, every one glazed.
    CHECK(glazedBays(B, 5).size() == 28);
    // Balconies: south, east and west facades (bearing 95..265), every other bay: bays 1, 3, 5.
    {
        const auto* b = piece(B, bld::Part::Balcony, 5);
        std::set<std::pair<int, int>> bays;
        std::set<std::string> sides;
        for (const auto& f : b->faces) bays.insert({f.facade, f.bay}), sides.insert(bld::compass(f.orientation));
        CHECK(bays.size() == 3);   // the south facade only (east 90 and west 270 fall outside 95..265)
        CHECK(sides.size() == 1 && sides.count("S"));
        // Two solids a balcony: the slab (6 faces) and a U-shaped balustrade (10).
        CHECK(b->brep->m_F.Count() == 3 * (6 + 10));
    }
    // Closed solids: slabs, walls, frames, cores, floors.
    for (const auto& p : B.pieces) {
        if (p.part == bld::Part::Glass) continue;
        if (!closedShells(*p.brep)) {
            std::printf("    not closed: %s storey %d %s\n", bld::partName(p.part), p.storey, p.kind.c_str());
            CHECK(false);
            break;
        }
        CHECK(p.faces.size() == size_t(p.brep->m_F.Count()));
    }
    // Built straight into the brep: single solids face outwards, and a slab holds its area times its thickness.
    {
        const auto* sl = piece(B, bld::Part::Slab, 3);
        CHECK(sl && sl->brep->IsSolid() && sl->brep->SolidOrientation() != 0);
        const auto* fl = piece(B, bld::Part::Floor, 3);
        CHECK(fl && fl->brep->IsSolid() && outward(*fl->brep));
        ON_BoundingBox bb = fl ? fl->brep->BoundingBox() : ON_BoundingBox();
        CHECK(near(bb.m_max.z - bb.m_min.z, 3.0, 1e-9) && near(bb.m_max.x - bb.m_min.x, 26, 1e-9));
        const auto* w = piece(B, bld::Part::Wall, 3);
        CHECK(w && w->brep->IsValid());
        if (w && !w->brep->IsValid()) {
            ON_wString s;
            ON_TextLog log(s);
            w->brep->IsValid(&log);
            std::printf("    %s\n", ON_String(s).Array() ? std::string(ON_String(s).Array()).substr(0, 1200).c_str() : "");
        }
        const auto* fr = piece(B, bld::Part::Frame, 3);
        CHECK(fr && fr->brep->IsValid());
    }
    // Wall faces know their facade's orientation; the south one looks south.
    const auto* w = piece(B, bld::Part::Wall, 3);
    std::set<std::string> looks;
    for (const auto& f : w->faces) looks.insert(bld::compass(f.orientation));
    CHECK(looks.size() == 4);
    // The ground floor reads differently: residential, taller, an entrance door on the south facade.
    CHECK(B.storeys[0].function == "residential");
    CHECK(countParts(B, bld::Part::Canopy, 0) == 1);
}

// A slab office: 64 x 16, eight storeys; curtain walls in 8.4 m bays, two cores along the slab.
TEST(building_45c_slab_office)
{
    bld::Input in;
    in.footprint = rect(0, 0, 64, 16);
    in.storeys = 8;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
    r.function = "office";
    const bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok);
    if (!B.ok) return;
    CHECK(B.storeys.size() == 8);
    CHECK(near(B.storeys[0].height, 4.8, 1e-9));
    CHECK(near(B.storeys[3].height, 4.0, 1e-9));
    CHECK(B.cores == 2);
    // 64 / 8.4 -> 8 bays on the long facades, 16 / 8.4 -> 2 on the ends: 20 bays a storey.
    CHECK(glazedBays(B, 3).size() == 20);
    CHECK(countParts(B, bld::Part::Balcony) == 0);
    // Panes: about 1.4 m wide: 8 m bay openings in 6 panes, so many more panes than bays.
    const auto* g = piece(B, bld::Part::Glass, 3);
    CHECK(g && g->brep->m_F.Count() >= 20 * 4);
    // The cores sit inside the plan, clear of the facades.
    const auto* c = piece(B, bld::Part::Core, 3);
    CHECK(c);
    if (c) {
        const ON_BoundingBox bb = c->brep->BoundingBox();
        CHECK(bb.m_min.y > 0.3 + 1.0 && bb.m_max.y < 16 - 1.3);
        CHECK(near(bb.m_max.z - bb.m_min.z, 4.0, 1e-9));
    }
    // A larger bay and window ratio given: fewer bays.
    r.bayWidth = 12.8;
    const bld::Building B2 = bld::build(in, r, 1e-6);
    CHECK(glazedBays(B2, 3).size() == 5 * 2 + 1 * 2);
}

// A perimeter block (a courtyard), mixed use: shops below with a canopy, homes above, the top storey stepped back.
TEST(building_45c_perimeter_block)
{
    bld::Input in;
    in.footprint = rect(0, 0, 72, 60);
    in.footprint.holes.push_back({Pt(14, 14), Pt(14, 46), Pt(58, 46), Pt(58, 14)});  // clockwise
    in.storeys = 6;
    in.type = "perimeter";
    bld::Rules r;
    r.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
    r.setbackAbove = -1;
    r.setbackDepth = 2.5;
    const bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok);
    if (!B.ok) {
        std::printf("    %s\n", B.why.c_str());
        return;
    }
    CHECK(B.function == "mixed");
    CHECK(B.storeys[0].function == "retail");
    CHECK(B.storeys[1].function == "residential");
    CHECK(near(B.storeys[0].height, 5.0, 1e-9));
    CHECK(B.storeys[5].plan.holes.size() == 1);
    CHECK(B.storeys[5].area < B.storeys[4].area - 100);  // stepped back on both sides of the ring
    CHECK(countParts(B, bld::Part::Roof, 5, "parapet") == 1);  // terrace parapets on the storey stepping back
    CHECK(B.cores >= 4);
    if (B.cores < 4) { std::printf("    cores %d\n", B.cores); for (const auto& w : B.warnings) std::printf("    warning: %s\n", w.c_str()); }
    // Shopfronts: the ground floor's glass carries big panes; canopies along the four street facades only.
    const auto* cn = piece(B, bld::Part::Canopy, 0);
    CHECK(cn && cn->brep->m_F.Count() == 4 * 6);
    // Courtyard facades are walls too: facades numbered 0..7 on every storey.
    std::set<int> facades;
    for (const auto& f : piece(B, bld::Part::Wall, 2)->faces) facades.insert(f.facade);
    CHECK(facades.size() == 8);
    // Balconies on the south-facing sides: the north side of the courtyard looks south.
    std::set<std::string> balconySides;
    for (const auto& f : piece(B, bld::Part::Balcony, 2)->faces) balconySides.insert(bld::compass(f.orientation));
    CHECK(balconySides.count("S") == 1 && balconySides.count("N") == 0);
    for (const auto& p : B.pieces)
        if (p.part != bld::Part::Glass && !closedShells(*p.brep)) {
            std::printf("    not closed: %s storey %d %s\n", bld::partName(p.part), p.storey, p.kind.c_str());
            CHECK(false);
            break;
        }
}

// Rules by side, per-facade hints, pitched roofs, a setback on one side, a tapered hand-made mass.
TEST(building_45c_rules_and_masses)
{
    bld::Input in;
    in.footprint = rect(0, 0, 30, 12);
    in.storeys = 4;
    bld::Rules r;
    r.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
    r.function = "residential";
    r.window = "S=french N=ribbon E=none W=none";
    r.balconies = "none";
    bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok);
    // East and west blank: glazed bays only on facades 0 (south) and 2 (north).
    std::set<int> glazed;
    for (const auto& f : piece(B, bld::Part::Glass, 2)->faces) glazed.insert(f.facade);
    CHECK(glazed == std::set<int>({0, 2}));
    // A hint on the north face asks for balconies there; the rule says none elsewhere.
    r.window = "auto";
    in.hints.push_back({Pt(30, 12), Pt(0, 12), bld::FacadeHint{"", -1, 1}});
    B = bld::build(in, r, 1e-6);
    std::set<std::string> sides;
    if (const auto* b = piece(B, bld::Part::Balcony, 2))
        for (const auto& f : b->faces) sides.insert(bld::compass(f.orientation));
    CHECK(sides == std::set<std::string>({"N"}));
    in.hints.clear();
    // Pitched roofs: a closed solid over the top storey.
    for (const char* t : {"gable", "hip", "hip-and-gable", "mansard"}) {
        r.roof = t;
        B = bld::build(in, r, 1e-6);
        const auto* rf = piece(B, bld::Part::Roof, 4, "roof");
        CHECK(B.ok && rf && rf->brep->IsSolid());
        CHECK(countParts(B, bld::Part::Roof, 4, "parapet") == 0);
        CHECK(B.height > 3.6 + 3 * 3.0 + 2);
    }
    r.roof = "flat";
    // A setback on the south side only, above storey 2.
    r.setbackAbove = 2, r.setbackDepth = 3, r.setbackSides = "S";
    B = bld::build(in, r, 1e-6);
    CHECK(near(B.storeys[2].area, 9 * 30, 1e-6));
    CHECK(near(B.storeys[1].area, 12 * 30, 1e-6));
    // Wrong words are refused with the right message.
    r.window = "portholes";
    CHECK(!bld::build(in, r, 1e-6).ok);
    r.window = "auto", r.function = "castle";
    CHECK(!bld::build(in, r, 1e-6).ok);
    r.function = "residential", r.roof = "dome";
    CHECK(!bld::build(in, r, 1e-6).ok);
    // A tapered mass (given as a plan at each height): storeys follow it.
    r = bld::Rules();
    r.function = "office";
    bld::Input t;
    t.footprint = rect(0, 0, 40, 40);
    t.height = 40;
    t.planAt = [](double z, Region& out) {
        if (z > 40) return false;
        const double s = z * 0.25;
        out = rect(s, s, 40 - s, 40 - s);
        return true;
    };
    B = bld::build(t, r, 1e-6);
    CHECK(B.ok && B.storeys.size() >= 8);
    CHECK(B.storeys.back().area < B.storeys[0].area * 0.6);
    // Millimetres: the same building, a thousand times larger.
    bld::Rules mm;
    mm.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
    mm.unit = 1000;
    bld::Input im;
    im.footprint = rect(0, 0, 26000, 26000);
    im.storeys = 6;
    B = bld::build(im, mm, 0.01);
    CHECK(B.ok && near(B.storeys[1].height, 3000, 1e-6) && B.cores == 1);
}

// A 45B block: roads -> blocks -> lots -> footprints, every building made without a failure, every solid closed.
TEST(building_45c_urban_block)
{
    using namespace dn::urban;
    auto road = [](std::vector<Pt> pts, double w) {
        Road r;
        r.pts = std::move(pts);
        r.width = w;
        return r;
    };
    std::vector<Road> roads = {road({Pt(0, 0), Pt(320, 0)}, 24), road({Pt(320, 0), Pt(320, 220)}, 24), road({Pt(320, 220), Pt(0, 220)}, 24),
                               road({Pt(0, 220), Pt(0, 0)}, 24), road({Pt(160, 0), Pt(160, 220)}, 16)};
    const BlocksResult br = blocksFromRoads(roads, {}, 40);
    CHECK(br.blocks.size() == 2);
    int buildings = 0, failures = 0, open = 0, pieces = 0, bays = 0, invalid = 0, faces = 0;
    double ms = 0;
    for (int method = 0; method < 3; ++method) {
        LotParams lp;
        lp.method = method == 0 ? LotMethod::Split : method == 1 ? LotMethod::Rows : LotMethod::Perimeter;
        std::vector<bld::Input> ins;
        for (const Block& b : br.blocks)
            for (const Lot& l : subdivideBlock(b, lp)) {
                if (l.interior) continue;
                Footprint f;
                std::string why;
                if (!footprintForLot(l.shape, l.front, l.corner, FootprintParams(), f, why)) continue;
                bld::Input in;
                in.footprint = f.shape;
                in.storeys = f.storeys;
                in.type = f.type;
                in.facing = l.facing;
                ins.push_back(in);
            }
        const auto t0 = std::chrono::steady_clock::now();
        for (const bld::Input& in : ins) {
            const auto tb = std::chrono::steady_clock::now();
            const bld::Building B = bld::build(in, bld::Rules(), 1e-6);
            ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count();
            ++buildings;
            if (!B.ok) {
                ++failures;
                std::printf("    failed: %s\n", B.why.c_str());
                continue;
            }
            bays += B.bays;
            for (const auto& p : B.pieces) {
                ++pieces;
                // card 59F: a curtain wall's spandrels, mullions and fins are faces like the glass (light), not solids
                const bool cw = p.kind == "spandrel" || p.kind == "mullion" || p.kind == "fin" || p.kind == "skin" || p.kind == "walkway";
                if (p.part != bld::Part::Glass && !cw && !closedShells(*p.brep)) ++open;
                if (!p.brep->IsValid()) ++invalid;
                faces += p.brep->m_F.Count();
            }
        }
        (void)t0;
    }
    std::printf("    45B block, three schemes: %d buildings, %d pieces, %d bays, %.0f ms (%.1f ms a building)\n", buildings, pieces, bays, ms,
                ms / std::max(1, buildings));
    CHECK(buildings >= 20);
    CHECK(failures == 0);
    CHECK(open == 0);
    CHECK(invalid == 0);
    std::printf("    %d faces, %d not valid\n", faces, invalid);
}

// Random plans and random rules: star-shaped plans (reflex corners, short edges), some with a courtyard; any function,
// window rule, balconies, setback and roof. Every building is made or says why; every solid is valid and closed.
TEST(building_45c_random)
{
    std::mt19937_64 rng(4503);
    std::uniform_real_distribution<double> U(0, 1);
    const char* functions[] = {"residential", "office", "retail", "mixed", "mixed-office", "auto"};
    const char* windows[] = {"auto", "punched", "french", "curtain", "ribbon", "shopfront", "none", "S=french N=ribbon"};
    const char* balconies[] = {"auto", "all", "alternate", "staggered", "none"};
    const char* roofs[] = {"flat", "flat", "flat", "hip", "gable", "shed", "hip-and-gable", "half-hip", "flat-top", "mansard"};
    const char* sides[] = {"all", "front", "S", "N E"};
    int made = 0, refused = 0, invalid = 0, open = 0;
    double ms = 0;
    for (int t = 0; t < 240; ++t) {
        bld::Input in;
        const int k = 4 + int(U(rng) * 9);
        const double r0 = 12 + U(rng) * 30;
        Ring ring;
        for (int i = 0; i < k; ++i) {
            const double a = 2 * ON_PI * (i + 0.3 * U(rng)) / k;
            const double r = r0 * (0.55 + 0.45 * U(rng));
            ring.push_back(Pt(r * std::cos(a), r * std::sin(a)));
        }
        in.footprint.outer = ring;
        if (U(rng) < 0.2) {
            const double h = r0 * 0.18;
            in.footprint.holes.push_back({Pt(-h, -h), Pt(-h, h), Pt(h, h), Pt(h, -h)});
        }
        in.storeys = 1 + int(U(rng) * 30);
        in.facing = ON_2dVector(U(rng) - 0.5, U(rng) - 0.5);
        bld::Rules r;
        r.facade = "windows";  // card 59F: 45C's window rules (Auto makes tall and office buildings a curtain wall: test_curtainwall_59f)
        r.function = functions[int(U(rng) * 6)];
        r.window = windows[int(U(rng) * 8)];
        r.balconies = balconies[int(U(rng) * 5)];
        r.roof = roofs[int(U(rng) * 10)];
        r.bayWidth = U(rng) < 0.5 ? 0 : 3 + U(rng) * 6;
        r.setbackAbove = U(rng) < 0.4 ? int(U(rng) * 8) - 2 : 0;
        r.setbackDepth = 1 + U(rng) * 4;
        r.setbackSides = sides[int(U(rng) * 4)];
        r.detail = U(rng) < 0.5 ? "full" : "simple";
        const auto t0 = std::chrono::steady_clock::now();
        const bld::Building B = bld::build(in, r, 1e-6);
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!B.ok) {
            ++refused;
            if (refused <= 3) std::printf("    refused: %s\n", B.why.c_str());
            continue;
        }
        ++made;
        for (const auto& p : B.pieces) {
            if (!p.brep->IsValid()) ++invalid;
            if (p.part != bld::Part::Glass && !closedShells(*p.brep)) ++open;
        }
    }
    std::printf("    240 random plans: %d made, %d refused, %d not valid, %d not closed, %.0f ms\n", made, refused, invalid, open, ms);
    CHECK(made >= 230);
    CHECK(invalid == 0);
    CHECK(open == 0);
}

// Speed: one 30-storey tower.
TEST(building_45c_speed)
{
    bld::Input in;
    in.footprint = rect(0, 0, 32, 28);
    in.storeys = 30;
    const auto t0 = std::chrono::steady_clock::now();
    const bld::Building B = bld::build(in, bld::Rules(), 1e-6);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int faces = 0;
    for (const auto& p : B.pieces) faces += p.brep->m_F.Count();
    std::printf("    30-storey tower: %zu pieces, %d faces, %.1f ms\n", B.pieces.size(), faces, ms);
    CHECK(B.ok);
    CHECK(ms < testing::loadScaled(3000));
}

// The node after 45B's nodes: outputs, attributes, layers and roles.
TEST(building_45c_node)
{
    const char* request = R"({"nodes": [
        {"name": "s", "kind": "crv.line", "set": {"Start": "0,0,0", "End": "200,0,0"}},
        {"name": "e", "kind": "crv.line", "set": {"Start": "200,0,0", "End": "200,160,0"}},
        {"name": "n", "kind": "crv.line", "set": {"Start": "200,160,0", "End": "0,160,0"}},
        {"name": "w", "kind": "crv.line", "set": {"Start": "0,160,0", "End": "0,0,0"}},
        {"name": "roads", "kind": "list"},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24"}},
        {"name": "lots", "kind": "urban.lots"},
        {"name": "fp", "kind": "urban.footprints"},
        {"name": "b", "kind": "arch.building"}],
      "links": ["s.Line -> roads.A", "e.Line -> roads.B", "n.Line -> roads.C", "w.Line -> roads.D",
                "roads.List -> blocks.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots", "fp.Masses -> b.Masses"]})";
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    CHECK(req.has_value());
    if (!req) return;
    const auto built = dn::nodes::buildGraph(g, *req);
    CHECK(built.ok);
    if (!built.ok) {
        std::printf("    %s\n", built.error.c_str());
        return;
    }
    dn::nodes::Evaluator ev(g);
    const auto t0 = std::chrono::steady_clock::now();
    ev.runAll(ctx);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    auto out = [&](const char* name, const char* port) -> const dn::nodes::Data& {
        static const dn::nodes::Data none;
        const auto id = dn::nodes::findNamedNode(g, name);
        const auto* s = g.state(id);
        const auto* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", name, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    };
    const auto& masses = out("fp", "Masses");
    const auto& count = out("b", "Buildings");
    CHECK(!count.empty() && *count[0].asInteger() == (long long)masses.size());
    std::printf("    graph: %zu masses -> buildings in %.0f ms (whole graph)\n", masses.size(), ms);
    for (const char* port : {"Slabs", "Walls", "Glass", "Roof", "Cores", "Floors"}) CHECK(!out("b", port).empty());
    CHECK(out("b", "Frames").empty());  // more than six buildings: Detail auto draws glass only
    const auto& walls = out("b", "Walls");
    if (!walls.empty()) {
        const at::AttrPtr a = at::attributesOf(walls[0]);
        for (const char* name : {"building", "storey", "part", "function", "kind", "wall", "orientation", "facing", "bay", "facade"}) CHECK(a && a->find(name));
    }
    const auto& floors = out("b", "Floors");
    if (!floors.empty()) {
        const ON_Geometry* geo = floors[0].asGeometry()->get();
        const auto attrs = dn::nodes::model::attrsOf(*geo);
        CHECK(attrs.layer && *attrs.layer == "Building::Floors");
        CHECK(attrs.userText && !attrs.userText->empty() && attrs.userText->front().first == "Diagram.Role");
    }
    CHECK(!out("b", "Metre").empty() && near(*out("b", "Metre")[0].asNumber(), 1, 1e-12));

    // Viewport handles (44D): the storey count up from the masses' foot, one storey a step; the bay width and the
    // setback depth in metres. A drag writes the value into the node.
    const auto bid = dn::nodes::findNamedNode(g, "b");
    const auto hs = dn::nodes::handles::handlesOf(g, bid);
    std::map<std::string, dn::nodes::handles::Handle> byInput;
    for (const auto& h : hs) byInput[h.input] = h;
    CHECK(byInput.count("Storeys") && byInput.count("Bay Width") && byInput.count("Setback Depth"));
    if (byInput.count("Storeys")) {
        const auto& h = byInput["Storeys"];
        CHECK(h.editable && h.shape == dn::nodes::handles::Shape::Arrow);
        CHECK(near(h.frame.origin.z, 0, 1e-9));                    // the masses' foot
        CHECK(near(h.scale, 3.0, 1e-9));                           // a typical storey
        dn::nodes::handles::HandleValue v;
        v.number = 9;
        CHECK(dn::nodes::handles::apply(g, h, dn::nodes::handles::fitted(h, v)));
        ev.runAll(ctx);
        const auto& st = out("b", "Storeys");
        bool all9 = !st.empty();
        for (const auto& s : st) all9 = all9 && *s.asInteger() == 9;
        CHECK(all9);
    }
    if (byInput.count("Bay Width")) CHECK(near(byInput["Bay Width"].scale, 1.0, 1e-12));  // metres in a metre model
    // The right panel's sections over the inputs; every section opens on a real input, in input order.
    const auto& secs = dn::nodes::inputSections("arch.building");
    CHECK(secs.size() == 13);  // 46E: and "Homes: unit plans and access"; 49A: and "Style"; 50C: and "Windows as components"; 59C: and "On a free mass"; 59F: and "Curtain wall"
    CHECK(dn::nodes::sectionStartingAt("arch.building", "Bay Width") == "Facade");
    CHECK(dn::nodes::sectionStartingAt("arch.building", "Sill").empty());
    int last = -1;
    for (const auto& [first, title] : secs) {
        const int at = g.kindOf(bid)->inputIndex(first);
        CHECK(at > last);
        last = at;
    }
}

// Hand-made masses: a round tower (faceted about one bay a facet, windows on every facet) and a slanted extrusion (not
// straight up: each storey's plan cut from the solid, so the storeys slide along).
TEST(building_45c_round_and_slanted)
{
    const char* request = R"({"nodes": [
        {"name": "round", "kind": "sf.cylinder", "set": {"Radius": "15", "Length": "40"}},
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": "24", "Y Size": "16"}},
        {"name": "srf", "kind": "sf.boundary"},
        {"name": "lean", "kind": "sf.extrude", "set": {"Direction": "12,0,30"}},
        {"name": "a", "kind": "arch.building", "set": {"Function": "residential", "Metre": "1"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "office", "Metre": "1"}}],
      "links": ["round.Cylinder -> a.Masses", "plan.Rectangle -> srf.Curves", "srf.Surfaces -> lean.Base", "lean.Extrusion -> b.Masses"]})";
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);  // card 46A: the plan's numbers are metres (Metre=1 now types metres)
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    CHECK(req.has_value());
    if (!req) return;
    const auto built = dn::nodes::buildGraph(g, *req);
    CHECK(built.ok);
    if (!built.ok) {
        std::printf("    %s\n", built.error.c_str());
        return;
    }
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    auto out = [&](const char* name, const char* port) -> const dn::nodes::Data& {
        static const dn::nodes::Data none;
        const auto id = dn::nodes::findNamedNode(g, name);
        const auto* s = g.state(id);
        const auto* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", name, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    };
    // The round tower: 40 m of homes (13 storeys), glass on (nearly) every facet of a typical storey.
    CHECK(!out("a", "Storeys").empty() && *out("a", "Storeys")[0].asInteger() == 13);
    std::set<int> facets, glazed;
    for (const auto& v : out("a", "Walls")) {
        const at::AttrPtr a = at::attributesOf(v);
        if (a && a->find("storey")->numberAt(0) == 4)
            for (size_t i = 0; i < a->find("facade")->size(); ++i) facets.insert(int(a->find("facade")->numberAt(i)));
    }
    for (const auto& v : out("a", "Glass")) {
        const at::AttrPtr a = at::attributesOf(v);
        if (a && a->find("storey")->numberAt(0) == 4)
            for (size_t i = 0; i < a->find("facade")->size(); ++i) glazed.insert(int(a->find("facade")->numberAt(i)));
    }
    std::printf("    round tower: %zu facets, %zu glazed\n", facets.size(), glazed.size());
    CHECK(facets.size() >= 20);
    CHECK(glazed.size() >= facets.size() * 9 / 10);
    // The slanted mass: each storey's slab sits further east, by 0.4 m a metre of height.
    double first = 0, last = 0;
    int lastStorey = -1;
    for (const auto& v : out("b", "Slabs")) {
        const at::AttrPtr a = at::attributesOf(v);
        const ON_BoundingBox bb = v.asGeometry()->get()->BoundingBox();
        const int st = int(a->find("storey")->numberAt(0));
        if (st == 0) first = bb.m_min.x;
        if (st > lastStorey) lastStorey = st, last = bb.m_min.x;
    }
    CHECK(lastStorey >= 5);
    CHECK(last > first + 6);
}

// Element Code (43B) on the mass's faces chooses windows per facade: blank on the north, a ribbon on the east.
TEST(building_45c_element_code)
{
    const char* request = R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": "30", "Y Size": "16"}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": "20"}},
        {"name": "code", "kind": "attr.code", "set": {"Domain": "face", "Code": "@window = -1\nif ny > 0.7 {\n    @window = 0\n}\nif nx > 0.7 {\n    @window = 4\n}"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Storeys": "5", "Metre": "1"}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> code.Geometry", "code.Geometry -> b.Masses"]})";
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);  // card 46A: the plan's numbers are metres (Metre=1 now types metres)
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    CHECK(req.has_value());
    if (!req) return;
    const auto built = dn::nodes::buildGraph(g, *req);
    CHECK(built.ok);
    if (!built.ok) return;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto id = dn::nodes::findNamedNode(g, "b");
    const auto* s = g.state(id);
    CHECK(s && s->error.empty());
    if (!s || !s->error.empty()) {
        if (s) std::printf("    %s\n", s->error.c_str());
        return;
    }
    const int gi = g.kindOf(id)->outputIndex("Glass");
    std::map<std::string, int> panes;  // per facing, storey 2
    for (const auto& v : s->outputs[size_t(gi)]) {
        const at::AttrPtr a = at::attributesOf(v);
        if (!a || a->find("storey")->numberAt(0) != 2) continue;
        const at::Column* f = a->find("facing");
        for (size_t i = 0; i < f->size(); ++i) ++panes[f->txt[i]];
    }
    CHECK(panes["N"] == 0);
    CHECK(panes["S"] > 0 && panes["W"] > 0);
    CHECK(panes["E"] >= 8);  // a ribbon across the 16 m east end in panes of about 1.35 m
}
