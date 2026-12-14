// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45B (docs/commands/procedural_architecture.md, 45B): blocks from roads (straight, curved, T and X junctions),
// road surfaces, lots (areas add up to the block, frontage, corner lots, no slivers) by the three methods, footprints by
// rule (inside the lot, setbacks, coverage, storeys), random sites without failures, speed, and the four nodes in a
// graph with their attributes.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

#include "core/Document.h"
#include "core/UrbanPlan.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

using namespace dn::urban;
namespace at = dn::nodes::attr;

namespace {

Road road(std::vector<Pt> pts, double w)
{
    Road r;
    r.pts = std::move(pts);
    r.width = w;
    return r;
}

// Four roads round a 200 x 200 square (centre lines), 20 wide.
std::vector<Road> square(double w = 20)
{
    return {road({Pt(0, 0), Pt(200, 0)}, w), road({Pt(200, 0), Pt(200, 200)}, w), road({Pt(200, 200), Pt(0, 200)}, w), road({Pt(0, 200), Pt(0, 0)}, w)};
}

double total(const std::vector<Block>& b)
{
    double a = 0;
    for (const Block& k : b) a += k.shape.area();
    return a;
}

bool near(double a, double b, double tol)
{
    return std::fabs(a - b) <= tol;
}

// Every point of `inner` inside `outer` or on it (within tol).
bool inside(const Ring& inner, const Ring& outer, double tol)
{
    for (const Pt& p : inner)
        if (!inRing(outer, p) && distToRing(outer, p) > tol) return false;
    return true;
}

struct LotCheck {
    bool sums = true, frontage = true, slivers = false;
    int corners = 0, interior = 0, count = 0;
};

LotCheck checkLots(const Block& b, const LotParams& p, std::vector<Lot>* keep = nullptr)
{
    LotCheck c;
    const std::vector<Lot> lots = subdivideBlock(b, p);
    double sum = 0;
    for (const Lot& l : lots) {
        sum += l.area;
        c.count++;
        c.corners += l.corner ? 1 : 0;
        c.interior += l.interior ? 1 : 0;
        if (!l.interior && l.frontage < p.minFrontage - 1e-6) c.frontage = false;
        const Obb o = orientedBox(l.shape.outer);
        if (l.area < 1.0 || 2 * o.hv < 1.0) c.slivers = true;
    }
    c.sums = near(sum, b.shape.area(), 1e-6 * b.shape.area());
    if (keep) *keep = lots;
    return c;
}

}  // namespace

// A square of roads with a cross street both ways (X): four blocks of 80 x 80 between the 20 m reserves.
TEST(urban_45b_blocks_x_junction)
{
    std::vector<Road> roads = square();
    roads.push_back(road({Pt(100, 0), Pt(100, 200)}, 20));
    roads.push_back(road({Pt(0, 100), Pt(200, 100)}, 20));
    const BlocksResult b = blocksFromRoads(roads, {});
    CHECK(b.blocks.size() == 4);
    for (const Block& k : b.blocks) {
        CHECK(near(k.shape.area(), 6400, 1e-6));
        CHECK(k.shape.outer.size() == 4);
        CHECK(std::count(k.front.begin(), k.front.end(), 1) == 4);
    }
    // Reading order: north first, west first.
    CHECK(centroid(b.blocks[0].shape.outer).y > 100 && centroid(b.blocks[0].shape.outer).x < 100);
}

// A T: a street from the south road up to the middle cross road (stopping on it), and one ending short of it (snapped).
TEST(urban_45b_blocks_t_junction)
{
    std::vector<Road> roads = square();
    roads.push_back(road({Pt(0, 100), Pt(200, 100)}, 20));
    roads.push_back(road({Pt(100, 0), Pt(100, 99.6)}, 16));  // ends 0.4 short: snapped onto the cross road
    const BlocksResult b = blocksFromRoads(roads, {});
    CHECK(b.blocks.size() == 3);
    CHECK(near(total(b.blocks), 180 * 80 + 2 * 82 * 80, 1e-6));
    // A wider street ending on a narrower one: no round end showing past the far side.
    std::vector<Road> r2 = square();
    r2.push_back(road({Pt(0, 100), Pt(200, 100)}, 10));
    r2.push_back(road({Pt(100, 0), Pt(100, 100)}, 30));
    const BlocksResult b2 = blocksFromRoads(r2, {});
    CHECK(b2.blocks.size() == 3);
    CHECK(near(b2.blocks[0].shape.area(), 180 * 85, 1e-6));  // the north block is a clean rectangle
    CHECK(b2.blocks[0].shape.outer.size() == 4);
}

// A curved road: the block's edge keeps half the width from it everywhere; a ring road gives a block with a hole.
TEST(urban_45b_blocks_curved_and_ring)
{
    std::vector<Road> roads = square(24);
    roads[2].pts.clear();
    for (int i = 0; i <= 60; ++i) {
        const double t = i / 60.0;
        roads[2].pts.push_back(Pt(200 - 200 * t, 200 + 40 * std::sin(t * ON_PI)));
    }
    const BlocksResult b = blocksFromRoads(roads, {});
    CHECK(b.blocks.size() == 1);
    if (b.blocks.empty()) return;
    const Block& k = b.blocks[0];
    double worst = 1e9;
    for (const Pt& p : k.shape.outer) {
        double d = 1e9;
        for (const Road& r : b.roads)
            for (size_t i = 0; i + 1 < r.pts.size(); ++i) d = std::min(d, distToSegment(p, r.pts[i], r.pts[i + 1]));
        worst = std::min(worst, d);
    }
    CHECK(worst > 12 - 1e-6);
    CHECK(k.shape.area() > 176 * 176 && k.shape.area() < 176 * 216);
    // A ring road (a closed centre line) inside a site: the land outside it and inside it.
    Road ring;
    for (int i = 0; i < 48; ++i) ring.pts.push_back(Pt(100 + 50 * std::cos(i * ON_PI / 24), 100 + 50 * std::sin(i * ON_PI / 24)));
    ring.closed = true;
    ring.width = 12;
    const Ring site = {Pt(0, 0), Pt(200, 0), Pt(200, 200), Pt(0, 200)};
    const BlocksResult b2 = blocksFromRoads({ring}, site);
    CHECK(b2.blocks.size() == 2);
    int withHole = 0;
    for (const Block& x : b2.blocks) withHole += x.shape.holes.empty() ? 0 : 1;
    CHECK(withHole == 1);
}

// Road surfaces: carriageway + pavements + blocks fill the road reserve and the blocks exactly; kerbs round the blocks.
TEST(urban_45b_road_surfaces)
{
    std::vector<Road> roads = square();
    roads.push_back(road({Pt(100, 0), Pt(100, 200)}, 20));
    const BlocksResult b = blocksFromRoads(roads, {});
    const RoadSurfaces s = roadSurfaces(b, {}, 3, 8);
    CHECK(s.kerbs.size() == 2 && s.pavements.size() == 2);
    double pave = 0, carriage = 0;
    for (const Region& g : s.pavements) pave += g.area();
    for (const Region& g : s.carriageway) carriage += g.area();
    // Each pavement: the kerb less the block; the kerb's corners rounded to 8 (a 3 m pavement round 80 x 180).
    const double kerbArea = (86 * 186 - 4 * (8 * 8 - ON_PI * 64 / 4));
    CHECK(near(pave, 2 * (kerbArea - 80 * 180), 2 * 0.02 * kerbArea));
    // The carriageway: the reserve less the pavements and blocks (here the 20 m ring and middle street, round outer corners).
    const double reserve = 220.0 * 220 - 4 * (100 - ON_PI * 100 / 4) - 180.0 * 180 + 20 * 180;
    CHECK(near(carriage + pave + total(b.blocks), reserve + total(b.blocks) - 20 * 180 + 20 * 180, 0.01 * reserve));
    CHECK(carriage > 0);
    for (size_t i = 0; i < s.kerbs.size(); ++i) CHECK(inside(b.blocks[i].shape.outer, s.kerbs[i], 1e-6));
}

// Lots by the three methods on a 160 x 100 block: they cover it exactly, every lot with Min Frontage on a street, no
// slivers; perimeter makes four corner lots and keeps the inside open; rows two rows back to back.
TEST(urban_45b_lots_methods)
{
    Block b;
    b.shape.outer = {Pt(0, 0), Pt(160, 0), Pt(160, 100), Pt(0, 100)};
    b.front.assign(4, 1);
    for (const LotMethod m : {LotMethod::Perimeter, LotMethod::Rows, LotMethod::Split}) {
        LotParams p;
        p.method = m;
        std::vector<Lot> lots;
        const LotCheck c = checkLots(b, p, &lots);
        std::printf("    %s: %d lots, %d corner, %d inside\n", lotMethodName(m), c.count, c.corners, c.interior);
        CHECK(c.sums);
        CHECK(c.frontage);
        CHECK(!c.slivers);
        CHECK(c.count >= 6);
        if (m == LotMethod::Perimeter) {
            CHECK(c.corners == 4);
            CHECK(c.interior == 1);
            for (const Lot& l : lots)
                if (!l.interior && !l.corner) CHECK(l.frontage > 0.6 * p.frontage && l.frontage < 1.6 * p.frontage);
        }
        if (m == LotMethod::Rows) {
            CHECK(c.corners == 4);
            CHECK(c.interior == 0);
        }
        // Each lot's front flags lie on the block's outline.
        for (const Lot& l : lots)
            for (size_t i = 0; i < l.front.size(); ++i)
                if (l.front[i]) CHECK(distToRing(b.shape.outer, l.shape.outer[i]) < 1e-6);
    }
    // Same seed, same lots; another seed, other lots (split).
    LotParams p;
    p.method = LotMethod::Split;
    p.seed = 3;
    const auto a1 = subdivideBlock(b, p), a2 = subdivideBlock(b, p);
    p.seed = 4;
    const auto a3 = subdivideBlock(b, p);
    CHECK(a1.size() == a2.size());
    bool same = a1.size() == a2.size(), differ = a1.size() != a3.size();
    for (size_t i = 0; same && i < a1.size(); ++i) same = a1[i].shape.outer == a2[i].shape.outer;
    for (size_t i = 0; !differ && i < a1.size(); ++i) differ = !(a1[i].shape.outer == a3[i].shape.outer);
    CHECK(same);
    CHECK(differ);
    // A block with only one street edge: lots there only, all with frontage (rows along it).
    Block one = b;
    one.front = {1, 0, 0, 0};
    LotParams q;
    q.method = LotMethod::Rows;
    const LotCheck c1 = checkLots(one, q);
    CHECK(c1.sums && c1.frontage && !c1.slivers);
}

// Shallow and odd blocks: a triangle, an L, a thin strip, a block with a hole: lots add up, no slivers, nothing fails.
TEST(urban_45b_lots_odd_blocks)
{
    std::vector<Block> blocks(4);
    blocks[0].shape.outer = {Pt(0, 0), Pt(150, 0), Pt(20, 110)};
    blocks[1].shape.outer = {Pt(0, 0), Pt(120, 0), Pt(120, 40), Pt(40, 40), Pt(40, 120), Pt(0, 120)};
    blocks[2].shape.outer = {Pt(0, 0), Pt(300, 0), Pt(300, 28), Pt(0, 28)};
    blocks[3].shape.outer = {Pt(0, 0), Pt(200, 0), Pt(200, 200), Pt(0, 200)};
    blocks[3].shape.holes = {{Pt(60, 60), Pt(60, 140), Pt(140, 140), Pt(140, 60)}};
    for (Block& b : blocks) b.front.assign(b.shape.outer.size(), 1);
    for (const Block& b : blocks)
        for (const LotMethod m : {LotMethod::Perimeter, LotMethod::Rows, LotMethod::Split}) {
            LotParams p;
            p.method = m;
            const LotCheck c = checkLots(b, p);
            if (!c.sums || c.slivers || c.count == 0) std::printf("    block of %zu corners, %s: sums %d slivers %d count %d\n", b.shape.outer.size(), lotMethodName(m), c.sums, c.slivers, c.count);
            CHECK(c.sums);
            CHECK(!c.slivers);
            CHECK(c.count >= 1);
        }
}

// Footprints: inside the lot behind its setbacks, within the coverage, storeys from FAR within the range; the rule's
// types: a corner lot an L, a narrow lot a slab across its width, a big lot a perimeter block with a courtyard, a square
// lot a point tower.
TEST(urban_45b_footprints)
{
    FootprintParams p;
    auto make = [&](const Ring& lot, std::vector<unsigned char> front, bool corner, Footprint& f) {
        std::string why;
        const bool ok = footprintForLot(Region{lot, {}}, front, corner, p, f, why);
        if (!ok) std::printf("    no footprint: %s\n", why.c_str());
        return ok;
    };
    Footprint f;
    // A row lot 24 x 32 fronting the south: a slab the whole width, 3 m back, 14 deep.
    const Ring row = {Pt(0, 0), Pt(24, 0), Pt(24, 32), Pt(0, 32)};
    CHECK(make(row, {1, 0, 0, 0}, false, f));
    CHECK(f.type == "slab");
    CHECK(inside(f.shape.outer, row, 1e-6));
    double ymin = 1e9, xmin = 1e9, xmax = -1e9;
    for (const Pt& q : f.shape.outer) ymin = std::min(ymin, q.y), xmin = std::min(xmin, q.x), xmax = std::max(xmax, q.x);
    CHECK(near(ymin, 3, 1e-6));
    CHECK(near(xmax - xmin, 24, 1e-6));
    CHECK(f.area <= p.coverage * 24 * 32 + 1e-6);
    CHECK(f.storeys >= p.minStoreys && f.storeys <= p.maxStoreys);
    CHECK(near(f.height, f.storeys * p.storeyHeight, 1e-9));
    CHECK(near(f.gfa, f.storeys * f.area, 1e-6));
    // Given clockwise, the same.
    Ring cw(row.rbegin(), row.rend());
    Footprint g;
    CHECK(make(cw, {0, 0, 1, 0}, false, g));  // edge 2 of the reversed ring is the south edge
    CHECK(near(g.area, f.area, 1e-6));
    // A corner lot: an L along both streets.
    const Ring corner = {Pt(0, 0), Pt(32, 0), Pt(32, 32), Pt(0, 32)};
    CHECK(make(corner, {1, 1, 0, 0}, true, f));
    CHECK(f.type == "l");
    CHECK(f.shape.outer.size() == 6);
    CHECK(inside(f.shape.outer, corner, 1e-6));
    // A big lot: a perimeter block with a courtyard.
    const Ring big = {Pt(0, 0), Pt(90, 0), Pt(90, 80), Pt(0, 80)};
    p.coverage = 0.6;
    CHECK(make(big, {1, 1, 1, 1}, false, f));
    CHECK(f.type == "perimeter");
    CHECK(f.shape.holes.size() == 1);
    CHECK(f.area <= 0.6 * 90 * 80 + 1e-6);
    // A square lot with side setbacks: a point tower.
    p.side = 6;
    p.coverage = 0.5;
    const Ring sq = {Pt(0, 0), Pt(45, 0), Pt(45, 45), Pt(0, 45)};
    CHECK(make(sq, {1, 0, 0, 0}, false, f));
    CHECK(f.type == "point");
    // FAR and the storey range: 2.5 on 2025 m2 over a 26 x 26 tower -> 7 storeys.
    CHECK(f.storeys == int(std::lround(2.5 * 45 * 45 / f.area)));
    // Setbacks that leave nothing; a type not known.
    p.front = 30;
    CHECK(!make(row, {1, 0, 0, 0}, false, f));
    p.front = 3;
    p.type = "pagoda";
    std::string why;
    CHECK(!footprintForLot(Region{row, {}}, {1, 0, 0, 0}, false, p, f, why) && why.find("unknown") == 0);
}

// Random sites: random roads (straight and bent, any width) across a random site; every method; nothing fails, lots
// add up to their blocks, footprints stay in their lots.
TEST(urban_45b_random_sites)
{
    std::mt19937_64 rng(45);
    std::uniform_real_distribution<double> U(0, 1);
    int blocksSeen = 0, lotsSeen = 0, fpSeen = 0, bad = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int trial = 0; trial < 150; ++trial) {
        const double S = 150 + 350 * U(rng);
        Ring site;
        const int ns = 3 + int(U(rng) * 5);
        for (int i = 0; i < ns; ++i) {
            const double a = 2 * ON_PI * i / ns + U(rng) * 0.5, r = S * (0.4 + 0.2 * U(rng));
            site.push_back(Pt(S / 2 + r * std::cos(a), S / 2 + r * std::sin(a)));
        }
        std::vector<Road> roads;
        const int nr = 1 + int(U(rng) * 6);
        for (int i = 0; i < nr; ++i) {
            Road r;
            const Pt a(U(rng) * S, U(rng) * S), b(U(rng) * S, U(rng) * S);
            const int bends = int(U(rng) * 4);
            r.pts.push_back(a);
            for (int k = 1; k <= bends; ++k) r.pts.push_back(Pt(a.x + (b.x - a.x) * k / (bends + 1) + (U(rng) - 0.5) * 40, a.y + (b.y - a.y) * k / (bends + 1) + (U(rng) - 0.5) * 40));
            r.pts.push_back(b);
            r.width = 6 + 30 * U(rng);
            roads.push_back(r);
        }
        const BlocksResult b = blocksFromRoads(roads, site);
        blocksSeen += int(b.blocks.size());
        (void)roadSurfaces(b, site, 3, 8);
        for (const Block& k : b.blocks) {
            LotParams p;
            p.method = LotMethod(trial % 3);
            p.seed = trial;
            p.frontage = 12 + 20 * U(rng);
            p.minFrontage = p.frontage * 0.5;
            p.depth = 15 + 30 * U(rng);
            const std::vector<Lot> lots = subdivideBlock(k, p);
            double sum = 0;
            for (const Lot& l : lots) {
                sum += l.area;
                Footprint f;
                std::string why;
                if (!l.interior && footprintForLot(l.shape, l.front, l.corner, FootprintParams{}, f, why)) {
                    ++fpSeen;
                    if (!inside(f.shape.outer, l.shape.outer, 1e-4 * S)) ++bad;
                }
            }
            lotsSeen += int(lots.size());
            if (!near(sum, k.shape.area(), 1e-6 * k.shape.area() + 1e-6)) {
                ++bad;
                std::printf("    trial %d block %d: lots %.6f of %.6f\n", trial, k.id, sum, k.shape.area());
            }
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    150 sites: %d blocks, %d lots, %d footprints, %d bad, %.0f ms\n", blocksSeen, lotsSeen, fpSeen, bad, ms);
    CHECK(bad == 0);
    CHECK(blocksSeen > 150);
    CHECK(lotsSeen > blocksSeen);
}

// Speed: a 1 km site cut by a 6 x 6 grid of streets (49 blocks), lots and footprints.
TEST(urban_45b_speed)
{
    std::vector<Road> roads;
    for (int i = 0; i <= 6; ++i) {
        roads.push_back(road({Pt(i * 160, 0), Pt(i * 160, 960)}, i % 3 ? 16 : 24));
        roads.push_back(road({Pt(0, i * 160), Pt(960, i * 160)}, i % 3 ? 16 : 24));
    }
    const auto t0 = std::chrono::steady_clock::now();
    const BlocksResult b = blocksFromRoads(roads, {});
    const auto t1 = std::chrono::steady_clock::now();
    const RoadSurfaces s = roadSurfaces(b, {}, 3.5, 9);
    const auto t2 = std::chrono::steady_clock::now();
    size_t lots = 0, fps = 0;
    std::vector<Lot> all;
    for (const Block& k : b.blocks) {
        auto ls = subdivideBlock(k, LotParams{});
        lots += ls.size();
        all.insert(all.end(), ls.begin(), ls.end());
    }
    const auto t3 = std::chrono::steady_clock::now();
    for (const Lot& l : all) {
        Footprint f;
        std::string why;
        if (!l.interior && footprintForLot(l.shape, l.front, l.corner, FootprintParams{}, f, why)) ++fps;
    }
    const auto t4 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("    36 blocks %.1f ms, road surfaces %.1f ms, %zu lots %.1f ms, %zu footprints %.1f ms\n", ms(t0, t1), ms(t1, t2), lots, ms(t2, t3), fps,
                ms(t3, t4));
    CHECK(b.blocks.size() == 36);
    CHECK(s.carriageway.size() >= 1);
    CHECK(ms(t0, t4) < testing::loadScaled(5000));
}

// The four nodes in one graph: blocks -> lots -> footprints, attributes on each, Count / Mean Area / Corner Lots.
TEST(urban_45b_nodes)
{
    const char* request = R"({"nodes": [
        {"name": "s", "kind": "crv.line", "set": {"Start": "0,0,0", "End": "200,0,0"}},
        {"name": "e", "kind": "crv.line", "set": {"Start": "200,0,0", "End": "200,160,0"}},
        {"name": "n", "kind": "crv.interp", "set": {"Points": "200,160,0;100,185,0;0,160,0"}},
        {"name": "w", "kind": "crv.line", "set": {"Start": "0,160,0", "End": "0,0,0"}},
        {"name": "x", "kind": "crv.line", "set": {"Start": "110,0,0", "End": "110,180,0"}},
        {"name": "roads", "kind": "list"},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24"}},
        {"name": "surf", "kind": "urban.roads"},
        {"name": "lots", "kind": "urban.lots"},
        {"name": "fp", "kind": "urban.footprints"}],
      "links": ["s.Line -> roads.A", "e.Line -> roads.B", "n.Curve -> roads.C", "w.Line -> roads.D", "x.Line -> roads.E",
                "roads.List -> blocks.Roads", "roads.List -> surf.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots"]})";
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);  // card 46A: drawn in metres; lengths are the model's units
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
    const auto& blocks = out("blocks", "Blocks");
    CHECK(blocks.size() == 2);
    const auto& lots = out("lots", "Lots");
    CHECK(lots.size() > 10);
    CHECK(!out("lots", "Count").empty() && *out("lots", "Count")[0].asInteger() == (long long)lots.size());
    CHECK(!out("lots", "Corner Lots").empty() && *out("lots", "Corner Lots")[0].asInteger() >= 6);
    CHECK(!out("lots", "Mean Area").empty() && *out("lots", "Mean Area")[0].asNumber() > 300);
    for (const char* a : {"lot", "block", "area", "frontage", "depth", "orientation", "facing", "corner", "interior", "front"}) {
        const at::AttrPtr attrs = at::attributesOf(lots.empty() ? dn::nodes::Value{} : lots[0]);
        CHECK(attrs && attrs->find(a));
    }
    const auto& fps = out("fp", "Footprints");
    const auto& masses = out("fp", "Masses");
    CHECK(fps.size() >= 10);
    CHECK(masses.size() >= 10);
    if (!masses.empty()) {
        const auto* brep = ON_Brep::Cast(masses[0].asGeometry()->get());
        CHECK(brep && brep->IsSolid());
        const at::AttrPtr attrs = at::attributesOf(masses[0]);
        CHECK(attrs && attrs->find("height") && attrs->find("storeys") && attrs->find("type"));
        ON_BoundingBox bb = brep ? brep->BoundingBox() : ON_BoundingBox();
        CHECK(attrs && near(bb.m_max.z - bb.m_min.z, attrs->find("height")->numberAt(0), 1e-6));
    }
    CHECK(!out("surf", "Carriageway").empty() && out("surf", "Pavements").size() == 2 && out("surf", "Kerbs").size() == 2);
    CHECK(!out("fp", "GFA").empty() && *out("fp", "GFA")[0].asNumber() > 0);
}
