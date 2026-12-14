// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72H (docs/commands/batch72_node_ecosystem.md, 72H 生成式小工具): aggregation, phyllotaxis, IFS, attractors,
// agents, the conformal lattice and TPMS infill, tweens, constrained shapes and numbers, by-key queries and baking to
// a file, each against what it must be, then every node from simple inputs.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/PolyMesh.h"
#include "core/VoxelField.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Generative.h"
#include "core/nodes/ModelContent.h"
#include "testing.h"

using namespace dn::nodes;
namespace gn = dn::nodes::gen;
using dn::PolyMesh;

namespace dn::nodes::kindlib {
const std::vector<std::string>& generativeWords();
}

namespace {

double since(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

PolyMesh boxMesh(double sx, double sy, double sz)
{
    PolyMesh m;
    for (int k = 0; k < 8; ++k) m.v.push_back(ON_3dPoint((k & 1) ? sx : 0, (k & 2) ? sy : 0, (k & 4) ? sz : 0));
    m.f = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    m.resetParents();
    return m;
}

PolyMesh sphere(double r, int nu, int nv)
{
    PolyMesh m;
    m.v.push_back(ON_3dPoint(0, 0, -r));
    for (int j = 1; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const double th = ON_PI * j / nv - ON_PI / 2, ph = 2 * ON_PI * i / nu;
            m.v.push_back(ON_3dPoint(r * std::cos(th) * std::cos(ph), r * std::cos(th) * std::sin(ph), r * std::sin(th)));
        }
    m.v.push_back(ON_3dPoint(0, 0, r));
    const int top = int(m.v.size()) - 1;
    auto at = [&](int j, int i) { return 1 + (j - 1) * nu + (i % nu); };
    for (int i = 0; i < nu; ++i) m.f.push_back({0, at(1, i + 1), at(1, i)});
    for (int j = 1; j + 1 < nv; ++j)
        for (int i = 0; i < nu; ++i) m.f.push_back({at(j, i), at(j, i + 1), at(j + 1, i + 1), at(j + 1, i)});
    for (int i = 0; i < nu; ++i) m.f.push_back({at(nv - 1, i), at(nv - 1, i + 1), top});
    m.resetParents();
    return m;
}

PolyMesh quadGrid(int nx, int ny, double sx, double sy, double tilt = 0)
{
    PolyMesh m;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const double x = -sx / 2 + sx * i / nx, y = -sy / 2 + sy * j / ny;
            m.v.push_back(ON_3dPoint(x, y, tilt * y));
        }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m.f.push_back({a, a + 1, a + nx + 2, a + nx + 1});
        }
    m.resetParents();
    return m;
}

ON_Mesh meshOf(const PolyMesh& m) { return dn::meshFromPoly(m); }

std::shared_ptr<ON_Brep> planeBrep(double s)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    ps->SetExtents(0, ON_Interval(0, s));
    ps->SetExtents(1, ON_Interval(0, s));
    ps->SetDomain(0, 0, s);
    ps->SetDomain(1, 0, s);
    auto b = std::make_shared<ON_Brep>();
    b->Create(ps);
    return b;
}

// Overlap volume of two boxes.
double overlap(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    double v = 1;
    for (int i = 0; i < 3; ++i) v *= std::max(0.0, std::min(a.m_max[i], b.m_max[i]) - std::max(a.m_min[i], b.m_min[i]));
    return v;
}

}  // namespace

TEST(generative_72h_1_aggregation)
{
    gn::AggPart brick;
    brick.name = "A";
    brick.mesh = meshOf(boxMesh(2, 1, 1));
    brick.connectors = gn::boxConnectors(brick.mesh.BoundingBox());
    CHECK(brick.connectors.size() == 6);
    std::string why;
    // Rules.
    auto rs = gn::parseAggRules("A0>B1; *>*\nBrick*>Brick2", why);
    CHECK(why.empty() && rs.size() == 3);
    CHECK(rs[0].a == "A" && rs[0].ca == 0 && rs[0].b == "B" && rs[0].cb == 1);
    CHECK(rs[1].a.empty() && rs[1].ca == -1 && rs[1].b.empty() && rs[1].cb == -1);
    CHECK(rs[2].a == "Brick" && rs[2].ca == -1 && rs[2].cb == 2);
    gn::parseAggRules("A0 B1", why);
    CHECK(!why.empty());
    // Random: 40 bricks, none passing into another.
    {
        gn::AggOptions o;
        o.count = 40;
        o.seed = 3;
        const auto t0 = std::chrono::steady_clock::now();
        const gn::AggResult r = gn::aggregate({brick}, {}, o);
        std::printf("  random: %zu placed, %zu links, %zu open, %d tried, %d clashes, %.1f ms\n", r.placed.size(), r.links.size(), r.open.size(), r.tried, r.clashes,
                    since(t0));
        CHECK(r.why.empty() && r.placed.size() == 40);
        double worst = 0;
        for (size_t i = 0; i < r.placed.size(); ++i)
            for (size_t j = i + 1; j < r.placed.size(); ++j) {
                ON_BoundingBox a = brick.mesh.BoundingBox(), b = a;
                a.Transform(r.placed[i].xform), b.Transform(r.placed[j].xform);
                worst = std::max(worst, overlap(a, b));
            }
        std::printf("  worst overlap %.3g\n", worst);
        CHECK(worst < 1e-6);
        CHECK(r.links.size() >= 39);
    }
    // Grammar: x+ to x- only: a straight row along x, 2 apart.
    {
        gn::AggOptions o;
        o.count = 8;
        o.mode = gn::AggMode::Grammar;
        o.turns = 1;
        const gn::AggResult r = gn::aggregate({brick}, gn::parseAggRules("A0>A1", why), o);
        CHECK(r.placed.size() == 8);
        bool row = true;
        for (size_t i = 0; i < r.placed.size(); ++i) {
            ON_3dPoint c(1, 0.5, 0.5);
            c.Transform(r.placed[i].xform);
            row = row && std::abs(c.x - (1 + 2.0 * double(i))) < 1e-9 && std::abs(c.y - 0.5) < 1e-9 && std::abs(c.z - 0.5) < 1e-9;
        }
        CHECK(row);
    }
    // Field: grows towards an attractor far along +y; a boundary keeps it inside a ball.
    {
        gn::AggOptions o;
        o.count = 25;
        o.mode = gn::AggMode::Field;
        o.attractors = {ON_3dPoint(0, 40, 0)};
        const gn::AggResult r = gn::aggregate({brick}, {}, o);
        double maxY = -1e9, maxX = -1e9;
        for (const auto& p : r.placed) {
            ON_3dPoint c(1, 0.5, 0.5);
            c.Transform(p.xform);
            maxY = std::max(maxY, c.y), maxX = std::max(maxX, std::abs(c.x));
        }
        std::printf("  field: reach y %.2f, |x| %.2f\n", maxY, maxX);
        CHECK(r.placed.size() == 25 && maxY > 10 && maxY > 2 * maxX);
        const ON_Mesh ball = meshOf(sphere(4, 32, 16));
        dn::TriangleTree bt(dn::trianglesOfMeshes({&ball}));
        gn::AggOptions ob;
        ob.count = 200;
        ob.boundary = &bt;
        ob.startPlane = ON_Plane(ON_3dPoint(-1, -0.5, -0.5), ON_3dVector(0, 0, 1));
        const gn::AggResult rb = gn::aggregate({brick}, {}, ob);
        bool inside = true;
        for (const auto& p : rb.placed) {
            ON_BoundingBox bb = brick.mesh.BoundingBox();
            bb.Transform(p.xform);
            inside = inside && bb.Center().DistanceTo(ON_3dPoint::Origin) < 4;
        }
        std::printf("  bounded: %zu placed (asked 200), %d outside tries\n", rb.placed.size(), rb.outside);
        CHECK(inside && rb.placed.size() >= 8 && rb.placed.size() < 200);
    }
    // Two kinds of part: rules only let B follow A.
    {
        gn::AggPart cube;
        cube.name = "B";
        cube.mesh = meshOf(boxMesh(1, 1, 1));
        cube.connectors = gn::boxConnectors(cube.mesh.BoundingBox());
        gn::AggOptions o;
        o.count = 12;
        o.mode = gn::AggMode::Grammar;
        const gn::AggResult r = gn::aggregate({brick, cube}, gn::parseAggRules("A0>B1; B0>A1", why), o);
        bool alternate = true;
        for (const auto& [x, y] : r.links) alternate = alternate && r.placed[size_t(x)].part != r.placed[size_t(y)].part;
        CHECK(r.placed.size() == 12 && alternate);
    }
}

TEST(generative_72h_2_phyllotaxis)
{
    gn::PhylloOptions o;
    o.count = 600;
    o.spacing = 1;
    const auto pts = gn::phyllotaxis(o);
    CHECK(pts.size() == 600);
    bool radii = true;
    for (int k = 0; k < 600; ++k) radii = radii && std::abs(pts[size_t(k)].p.DistanceTo(ON_3dPoint::Origin) - std::sqrt(double(k))) < 1e-9;
    CHECK(radii);
    // Even: in the outer half the gaps to the nearest point vary little.
    double lo = 1e9, hi = 0;
    for (int k = 300; k < 600; ++k) lo = std::min(lo, pts[size_t(k)].size), hi = std::max(hi, pts[size_t(k)].size);
    std::printf("  disc: nearest gaps %.3f to %.3f\n", 2 * lo, 2 * hi);
    CHECK(hi / lo < 1.6);
    int f1 = 0, f2 = 0;
    const auto spirals = gn::parastichies(pts, &f1, &f2);
    const std::set<int> fib = {3, 5, 8, 13, 21, 34, 55, 89};
    std::printf("  families %d and %d, %zu spirals\n", f1, f2, spirals.size());
    CHECK(fib.count(f1) && fib.count(f2) && f1 < f2 && spirals.size() >= size_t(f1 + f2) / 2);
    // Sphere: on it, half above the equator.
    o.shape = gn::PhylloShape::Sphere;
    o.radius = 5;
    const auto sp = gn::phyllotaxis(o);
    int up = 0;
    bool on = true;
    for (const auto& p : sp) on = on && std::abs(p.p.DistanceTo(ON_3dPoint::Origin) - 5) < 1e-9, up += p.p.z > 0;
    CHECK(on && std::abs(up - 300) <= 1);
    // On a square surface: by area, so as many in each half.
    const auto b = planeBrep(10);
    const auto ss = gn::phyllotaxisOnSurface(*b->m_F[0].SurfaceOf(), 400, 137.50776405);
    int left = 0, low = 0;
    for (const auto& p : ss) left += p.p.x < 5, low += p.p.y < 5;
    std::printf("  surface: %d left, %d low of 400\n", left, low);
    CHECK(ss.size() == 400 && std::abs(left - 200) < 30 && std::abs(low - 200) <= 2);
}

TEST(generative_72h_3_ifs_and_attractors)
{
    // Fern: taller than wide, all in its known box.
    auto fern = gn::chaosGame(gn::ifsMaps(gn::IfsPreset::Fern), 20000, 1);
    ON_BoundingBox b;
    for (const auto& p : fern) b.Set(ON_3dPoint(p.x, p.y, 0), true);
    std::printf("  fern box %.2f..%.2f x %.2f..%.2f\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y);
    CHECK(fern.size() == 20000 && b.m_min.x > -2.3 && b.m_max.x < 2.8 && b.m_min.y > -0.01 && b.m_max.y < 10.01 && b.m_max.y - b.m_min.y > 1.8 * (b.m_max.x - b.m_min.x));
    // Sierpinski: nothing in the middle triangle's centre.
    auto sier = gn::chaosGame(gn::ifsMaps(gn::IfsPreset::Sierpinski), 20000, 2);
    const ON_2dPoint mid(0.5, std::sqrt(3.0) / 6 * 0.5 + 0.08);
    int near = 0;
    for (const auto& p : sier) near += std::hypot(p.x - mid.x, p.y - mid.y) < 0.05;
    CHECK(near == 0);
    // Dragon: 2^n steps, ends sqrt(2)^n apart; Koch: 3 * 4^n steps, closed.
    for (int n : {4, 8, 10}) {
        const auto d = gn::ifsCurve(gn::IfsPreset::Dragon, n);
        const double ends = std::hypot(d.back().x - d.front().x, d.back().y - d.front().y);
        CHECK(int(d.size()) == (1 << n) + 1 && std::abs(ends - std::pow(std::sqrt(2.0), n)) < 1e-6);
    }
    const auto k = gn::ifsCurve(gn::IfsPreset::Koch, 3);
    CHECK(int(k.size()) == 3 * 64 + 1 && std::hypot(k.back().x - k.front().x, k.back().y - k.front().y) < 1e-6);
    std::string why;
    CHECK(gn::parseMaps("0.5 0 0 0.5 0 0; 0.5 0 0 0.5 0.5 0 1", why).size() == 2 && why.empty());
    gn::parseMaps("1 2 3", why);
    CHECK(!why.empty());
    // Lorenz: bounded, both wings.
    const auto lz = gn::attractorTrails(gn::AttractorType::Lorenz, 1, 20000, 0, 500, gn::attractorStart(gn::AttractorType::Lorenz), 1);
    CHECK(lz.size() == 1);
    double lox = 0, hix = 0, loz = 1e9, hiz = -1e9;
    for (int i = 0; i < lz[0].Count(); ++i) lox = std::min(lox, lz[0][i].x), hix = std::max(hix, lz[0][i].x), loz = std::min(loz, lz[0][i].z), hiz = std::max(hiz, lz[0][i].z);
    std::printf("  lorenz x %.1f..%.1f z %.1f..%.1f\n", lox, hix, loz, hiz);
    CHECK(lox < -10 && hix > 10 && hix < 30 && loz > 0 && hiz < 55);
    for (auto t : {gn::AttractorType::Rossler, gn::AttractorType::Aizawa, gn::AttractorType::Thomas, gn::AttractorType::Halvorsen, gn::AttractorType::Chen,
                   gn::AttractorType::Dadras}) {
        const auto tr = gn::attractorTrails(t, 3, 3000, 0, 100, gn::attractorStart(t), 1);
        CHECK(tr.size() == 3 && tr[0].Count() == 3000);
    }
}

TEST(generative_72h_4_agents)
{
    // Alignment alone lines them up.
    gn::FlockOptions o;
    o.count = 80, o.steps = 300, o.separation = 0.3, o.alignment = 1.5, o.cohesion = 0.3, o.radius = 4, o.speed = 0.2, o.size = 6;
    std::vector<ON_3dVector> heads;
    gn::flock(o, &heads);
    ON_3dVector mean(0, 0, 0);
    for (const auto& h : heads) mean += h / h.Length();
    const double polar = mean.Length() / double(heads.size());
    std::printf("  flock order %.2f\n", polar);
    CHECK(polar > 0.6);
    // On a sphere: they stay on it.
    const ON_Mesh ball = meshOf(sphere(5, 48, 24));
    gn::AgentSurface s = gn::agentSurface(ball);
    o.surface = &s;
    o.steps = 120;
    const auto on = gn::flock(o);
    double worst = 0;
    for (const auto& t : on)
        for (int i = 0; i < t.Count(); ++i) worst = std::max(worst, std::abs(t[i].DistanceTo(ON_3dPoint::Origin) - 5));
    std::printf("  on the sphere: off by %.3f at most\n", worst);
    CHECK(worst < 0.05);
    // Crawlers: following the trail gathers it more than wandering does.
    const PolyMesh grid = quadGrid(40, 40, 20, 20);
    auto share = [&](gn::CrawlFollow f) {
        gn::CrawlOptions c;
        c.count = 200, c.steps = 300, c.stepLength = 0.1, c.follow = f, c.seed = 4;
        const gn::CrawlResult r = gn::crawl(grid, c);
        std::vector<double> d = r.density;
        std::sort(d.rbegin(), d.rend());
        double top = 0, all = 0;
        for (size_t i = 0; i < d.size(); ++i) all += d[i], top += i < d.size() / 10 ? d[i] : 0;
        bool flat = true;
        for (const auto& t : r.trails)
            for (int i = 0; i < t.Count(); ++i) flat = flat && std::abs(t[i].z) < 1e-9 && std::abs(t[i].x) <= 10 + 1e-9 && std::abs(t[i].y) <= 10 + 1e-9;
        CHECK(flat);
        return all > 0 ? top / all : 0;
    };
    const double trail = share(gn::CrawlFollow::Trail), wander = share(gn::CrawlFollow::Wander);
    std::printf("  top tenth holds %.2f of the trail (Trail) and %.2f (Wander)\n", trail, wander);
    CHECK(trail > wander + 0.05);
    // Slope: down a tilted plane.
    {
        const PolyMesh tilted = quadGrid(30, 30, 20, 20, 0.5);
        gn::CrawlOptions c;
        c.count = 40, c.steps = 150, c.stepLength = 0.1, c.follow = gn::CrawlFollow::Slope, c.wander = 0;
        const gn::CrawlResult r = gn::crawl(tilted, c);
        int down = 0, n = 0;
        for (const auto& t : r.trails) {
            if (t.Count() < 20) continue;
            ++n;
            down += t[t.Count() - 1].z < t[0].z - 0.5;
        }
        std::printf("  slope: %d of %d trails went down\n", down, n);
        CHECK(n > 0 && down >= n * 9 / 10);
    }
    // Bundling: two crossing groups of lines; each group's middles come together, ends stay.
    std::vector<ON_Polyline> lines;
    for (int i = 0; i < 8; ++i) {
        ON_Polyline l;
        l.Append(ON_3dPoint(0, i * 0.6, 0));
        l.Append(ON_3dPoint(10, i * 0.6 + 0.3, 0));
        lines.push_back(l);
    }
    gn::BundleOptions bo;
    const auto bl = gn::bundle(lines, bo);
    CHECK(bl.size() == 8);
    auto spread = [&](const std::vector<ON_Polyline>& ls) {
        double lo = 1e9, hi = -1e9;
        for (const auto& l : ls) {
            const ON_3dPoint m = l.PointAt(0.5 * (l.Count() - 1));
            lo = std::min(lo, m.y), hi = std::max(hi, m.y);
        }
        return hi - lo;
    };
    std::printf("  bundle: middles spread %.2f -> %.2f\n", spread(lines), spread(bl));
    CHECK(spread(bl) < 0.5 * spread(lines));
    bool ends = true;
    for (size_t i = 0; i < bl.size(); ++i) ends = ends && bl[i][0] == lines[i][0] && bl[i][bl[i].Count() - 1] == lines[i][1];
    CHECK(ends);
}

TEST(generative_72h_5_volume_lattice)
{
    const ON_Mesh ball = meshOf(sphere(5, 64, 32));
    gn::VolumeLatticeOptions o;
    o.cell = 1;
    o.layers = 3;
    o.grade = 1.3;
    const auto t0 = std::chrono::steady_clock::now();
    const gn::VolumeLatticeResult r = gn::volumeLattice(ball, o);
    std::printf("  ball: %s%zu struts, %zu nodes, %d layers, %zu skin faces, %.0f ms\n", r.why.c_str(), r.struts.size(), r.nodes.size(), r.layers, r.skin.f.size(), since(t0));
    CHECK(r.why.empty() && r.layers == 3 && r.struts.size() > 500);
    // Every node at its layer's depth (0, 1, 2.3, 3.99), inside the ball.
    const double depths[] = {0, 1, 2.3, 3.99};
    double worst = 0;
    int quads = 0;
    for (const auto& f : r.skin.f) quads += f.size() == 4;
    for (size_t i = 0; i < r.nodes.size(); ++i) {
        const double d = 5 - r.nodes[i].DistanceTo(ON_3dPoint::Origin);
        double best = 1e9;
        for (double x : depths) best = std::min(best, std::abs(d - x));
        // Pyramid-free: every node is on a layer.
        worst = std::max(worst, best);
    }
    std::printf("  nodes off their layer by %.3f at most; %d of %zu skin faces quads\n", worst, quads, r.skin.f.size());
    CHECK(worst < 0.2);
    CHECK(quads > int(r.skin.f.size()) * 8 / 10);
    // A thin plate stops after the layers that fit.
    const ON_Mesh plate = meshOf(boxMesh(10, 10, 1.6));
    gn::VolumeLatticeOptions op;
    op.cell = 0.5;
    op.layers = 5;
    op.grade = 1;
    const gn::VolumeLatticeResult rp = gn::volumeLattice(plate, op);
    std::printf("  plate: %d layers, %zu struts\n", rp.layers, rp.struts.size());
    CHECK(rp.why.empty() && rp.layers >= 1 && rp.layers <= 2);
    // Tubes.
    const ON_Mesh tubes = gn::strutTubes(r.struts, std::vector<double>(r.struts.size(), 0.05), r.nodes, std::vector<double>(r.nodes.size(), 0.07));
    CHECK(tubes.m_F.Count() > int(r.struts.size()) * 6);
}

TEST(generative_72h_6_nodes)
{
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    auto mesh = [](const PolyMesh& m) { return Value::geometry(std::make_shared<ON_Mesh>(dn::meshFromPoly(m))); };
    const Value brick = mesh(boxMesh(2, 1, 1)), ball = mesh(sphere(5, 48, 24)), grid = mesh(quadGrid(20, 20, 10, 10));
    const Value srf = Value::geometry(planeBrep(10));
    auto lineV = [](double x0, double y0, double x1, double y1) {
        return Value::geometry(std::make_shared<ON_LineCurve>(ON_Line(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0))));
    };
    struct Case {
        const char* kind;
        std::vector<std::pair<const char*, Data>> in;
        const char* output;
        size_t least;
    };
    const std::vector<Case> cases = {
        {"agg.aggregate", {{"Parts", {brick}}, {"Count", {Value::integer(20)}}}, "Parts", 20},
        {"agg.aggregate", {{"Parts", {brick}}, {"Count", {Value::integer(6)}}, {"Rules", {Value::text("A0>A1")}}, {"Mode", {Value::text("Grammar")}}}, "Parts", 6},
        {"gen.phyllotaxis", {{"Count", {Value::integer(200)}}}, "Points", 200},
        {"gen.phyllotaxis", {{"Count", {Value::integer(100)}}, {"Shape", {Value::text("Surface")}}, {"Surface", {srf}}}, "Points", 100},
        {"gen.phyllotaxis", {{"Count", {Value::integer(300)}}, {"Shape", {Value::text("Sphere")}}}, "Spirals", 5},
        {"gen.ifs", {{"Count", {Value::integer(5000)}}}, "Cloud", 1},
        {"gen.ifs", {{"Preset", {Value::text("Dragon")}}, {"Iterations", {Value::integer(8)}}}, "Curve", 1},
        {"gen.ifs", {{"Preset", {Value::text("Custom")}}, {"Maps", {Value::text("0.5 0 0 0.5 0 0; 0.5 0 0 0.5 0.5 0; 0.5 0 0 0.5 0 0.5")}}, {"Count", {Value::integer(1000)}}}, "Points", 1000},
        {"gen.attractor", {{"Steps", {Value::integer(2000)}}, {"Thickness", {Value::number(0.1)}}}, "Mesh", 1},
        {"agent.flock", {{"Count", {Value::integer(30)}}, {"Steps", {Value::integer(50)}}}, "Trails", 30},
        {"agent.flock", {{"Count", {Value::integer(20)}}, {"Steps", {Value::integer(40)}}, {"Mesh", {ball}}, {"Thickness", {Value::number(0.05)}}}, "Mesh", 1},
        {"agent.crawl", {{"Mesh", {grid}}, {"Count", {Value::integer(30)}}, {"Steps", {Value::integer(60)}}}, "Trails", 20},
        {"agent.bundle", {{"Curves", {lineV(0, 0, 10, 1), lineV(0, 1, 10, 2), lineV(0, 2, 10, 2.5)}}}, "Curves", 3},
        {"lattice.conformal", {{"Solid", {ball}}, {"Cell", {Value::number(1.5)}}, {"Layers", {Value::integer(2)}}}, "Mesh", 1},
        {"sdf.tpms_infill", {{"Solid", {ball}}, {"Resolution", {Value::integer(32)}}}, "SDF", 1},
        {"tween.curves", {{"Curves", {lineV(0, 0, 10, 0), lineV(0, 5, 10, 8), lineV(0, 10, 10, 10)}}, {"Count", {Value::integer(7)}}}, "Curves", 7},
        {"tween.curves", {{"Curves", {lineV(1, 1, 9, 1), lineV(1, 9, 9, 9)}}, {"Count", {Value::integer(3)}}, {"Surface", {srf}}}, "Curves", 3},
        {"tween.meshes", {{"Mesh A", {grid}}, {"Mesh B", {grid}}}, "Meshes", 5},
        {"tween.values", {{"A", {Value::number(0)}}, {"B", {Value::number(10)}}, {"Count", {Value::integer(6)}}}, "Values", 6},
        {"shape.rect_area", {{"Area", {Value::number(50)}}, {"Ratio", {Value::number(2)}}}, "Rectangle", 1},
        {"shape.ellipse_area", {{"Area", {Value::number(50)}}}, "Ellipse", 1},
        {"numbers.share", {{"Weights", {Value::number(1), Value::number(2), Value::number(3)}}, {"Multiple", {Value::number(5)}}}, "Shares", 3},
        {"numbers.round_to", {{"Number", {Value::number(7.4)}}, {"Multiple", {Value::number(3)}}}, "Number", 1},
        {"model.bake_file", {{"Objects", {brick}}}, "File", 1},
    };
    for (const Case& c : cases) {
        Graph g;
        Evaluator ev(g);
        const NodeId n = g.add(c.kind);
        CHECK(n != 0);
        if (!n) continue;
        for (const auto& [port, d] : c.in) g.setValue(n, port, d);
        const auto t0 = std::chrono::steady_clock::now();
        ev.runAll(ctx);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(c.output) : -1;
        const size_t got = s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)].size() : 0;
        if (!s || !s->error.empty() || got < c.least) std::printf("  %s: %s (%zu %s)\n", c.kind, s ? s->error.c_str() : "no state", got, c.output);
        else std::printf("  %s: %zu %s, %.0f ms\n", c.kind, got, c.output, since(t0));
        CHECK(s && s->error.empty() && got >= c.least);
        CHECK(!kindDescription(c.kind).empty());
    }
    auto run1 = [&](const char* kind, std::vector<std::pair<const char*, Data>> in, const char* output) {
        Graph g;
        Evaluator ev(g);
        const NodeId n = g.add(kind);
        for (const auto& [port, d] : in) g.setValue(n, port, d);
        ev.runAll(ctx);
        const NodeState* s = g.state(n);
        const int o = g.kindOf(n)->outputIndex(output);
        return s && s->error.empty() ? s->outputs[size_t(o)] : Data{};
    };
    // Values.
    const Data v = run1("tween.values", {{"A", {Value::number(0)}}, {"B", {Value::number(10)}}, {"Count", {Value::integer(6)}}}, "Values");
    CHECK(v.size() == 6 && v[1].asNumber() && std::abs(*v[1].asNumber() - 2) < 1e-12 && std::abs(*v[5].asNumber() - 10) < 1e-12);
    ON_Plane pb = ON_Plane::World_xy;
    pb.Rotate(ON_PI / 2, ON_3dVector(0, 0, 1));
    pb.origin = ON_3dPoint(10, 0, 0);
    const Data pl = run1("tween.values", {{"A", {Value::plane(ON_Plane::World_xy)}}, {"B", {Value::plane(pb)}}, {"Count", {Value::integer(3)}}}, "Values");
    CHECK(pl.size() == 3 && pl[1].asPlane() && std::abs(pl[1].asPlane()->xaxis.x - std::sqrt(0.5)) < 1e-9 && std::abs(pl[1].asPlane()->origin.x - 5) < 1e-9);
    const Data col = run1("tween.values", {{"A", {Value::text("#000000")}}, {"B", {Value::text("#ffffff")}}, {"Count", {Value::integer(3)}}}, "Values");
    CHECK(col.size() == 3 && col[1].asText() && (*col[1].asText() == "#808080" || *col[1].asText() == "#7f7f7f"));
    // Tween through three lines: the middle one at the middle.
    const Data tc = run1("tween.curves", {{"Curves", {lineV(0, 0, 10, 0), lineV(0, 5, 10, 8), lineV(0, 10, 10, 10)}}, {"Count", {Value::integer(5)}}}, "Curves");
    CHECK(tc.size() == 5);
    if (tc.size() == 5) {
        const ON_Curve* m = ON_Curve::Cast(tc[2].asGeometry()->get());
        CHECK(m && m->PointAtStart().DistanceTo(ON_3dPoint(0, 5, 0)) < 1e-9 && m->PointAtEnd().DistanceTo(ON_3dPoint(10, 8, 0)) < 1e-9);
    }
    // Shapes and numbers.
    const Data w = run1("shape.rect_area", {{"Area", {Value::number(50)}}, {"Ratio", {Value::number(2)}}}, "Width");
    CHECK(w.size() == 1 && std::abs(*w[0].asNumber() - 10) < 1e-12);
    const Data ra = run1("shape.ellipse_area", {{"Area", {Value::number(50)}}, {"Ratio", {Value::number(2)}}}, "Radius A");
    const Data rb = run1("shape.ellipse_area", {{"Area", {Value::number(50)}}, {"Ratio", {Value::number(2)}}}, "Radius B");
    CHECK(std::abs(ON_PI * *ra[0].asNumber() * *rb[0].asNumber() - 50) < 1e-9 && std::abs(*ra[0].asNumber() / *rb[0].asNumber() - 2) < 1e-9);
    const Data sh = run1("numbers.share", {{"Total", {Value::number(100)}}, {"Weights", {Value::number(1), Value::number(2), Value::number(3)}}, {"Multiple", {Value::number(5)}}}, "Shares");
    CHECK(sh.size() == 3 && *sh[0].asNumber() == 15 && *sh[1].asNumber() == 35 && *sh[2].asNumber() == 50);
    const Data rt = run1("numbers.round_to", {{"Number", {Value::number(7.4)}}, {"Multiple", {Value::number(3)}}, {"Mode", {Value::text("Up")}}}, "Number");
    CHECK(rt.size() == 1 && *rt[0].asNumber() == 9);
    // Graded TPMS: the same block far from the origin gives the same sheets (the phase is not counted from the origin).
    auto infillFaces = [&](double shift) {
        ON_Mesh b = dn::meshFromPoly(boxMesh(8, 8, 8));
        b.Translate(ON_3dVector(shift, 0, 0));
        Graph g;
        Evaluator ev(g);
        const NodeId t = g.add("sdf.tpms_infill"), m = g.add("sdf.mesh");
        g.setValue(t, "Solid", {Value::geometry(std::make_shared<ON_Mesh>(b))});
        g.setValue(t, "Cell", {Value::number(2)});
        g.setValue(t, "Inner Cell", {Value::number(4)});
        g.setValue(t, "Resolution", {Value::integer(48)});
        g.setValue(m, "Resolution", {Value::integer(48)});
        g.connect(t, "SDF", m, "SDF");
        ev.runAll(ctx);
        const NodeState* s = g.state(m);
        const ON_Mesh* r = s && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asGeometry()
                               ? ON_Mesh::Cast(s->outputs[0][0].asGeometry()->get()) : nullptr;
        return r ? r->m_F.Count() : 0;
    };
    const int nearFaces = infillFaces(0), farFaces = infillFaces(100);
    std::printf("  graded gyroid: %d faces at the origin, %d at x 100\n", nearFaces, farFaces);
    CHECK(nearFaces > 1000 && std::abs(farFaces - nearFaces) < 0.05 * nearFaces);
    // Errors said plainly.
    CHECK(run1("tween.meshes", {{"Mesh A", {grid}}, {"Mesh B", {ball}}}, "Meshes").empty());
    CHECK(run1("agg.aggregate", {{"Parts", {brick}}, {"Rules", {Value::text("X0>A1")}}}, "Parts").empty());
}

TEST(generative_72h_7_model)
{
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    for (int i = 0; i < 5; ++i) {
        ON_LineCurve l(ON_Line(ON_3dPoint(i, 0, 0), ON_3dPoint(i, 1, 0)));
        const dn::ObjectId id = model.add(l);
        model.setObjectUserStrings(id, {{"type", i % 2 ? "door" : "window"}, {"n", std::to_string(i)}});
    }
    Graph g;
    Evaluator ev(g);
    const NodeId q = g.add("model.objects_by_key");
    g.setValue(q, "Key", {Value::text("type")});
    g.setValue(q, "Value", {Value::text("win*")});
    ev.runAll(ctx);
    const NodeState* s = g.state(q);
    CHECK(s && s->error.empty() && s->outputs[0].size() == 3 && s->outputs[1].size() == 3 && s->outputs[2].size() == 3);
    // Bake them to a file, with their user text, and read it back.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_72h_bake.3dm").string();
    std::filesystem::remove(path);
    const NodeId b = g.add("model.bake_file");
    g.connect(q, "Objects", b, "Objects");
    g.setValue(b, "File", {Value::text(path)});
    g.setValue(b, "Write", {Value::boolean(true)});
    ev.runAll(ctx);
    const NodeState* sb = g.state(b);
    CHECK(sb && sb->error.empty() && sb->outputs[1].size() == 1 && *sb->outputs[1][0].asInteger() == 3);
    dn::Document back;
    std::string why;
    CHECK(dn::read3dm(back, path, &why));
    int windows = 0;
    for (const auto& o : back.objects())
        for (const auto& kv : o.userStrings) windows += kv.first == "type" && kv.second == "window";
    CHECK(back.objects().size() == 3 && windows == 3);
    // Import Block Definition with Link: the block in the model keeps the link.
    const NodeId im = g.add("model.block.import");
    g.setValue(im, "File", {Value::text(path)});
    g.setValue(im, "Link", {Value::boolean(true)});
    ev.runAll(ctx);
    const NodeState* si = g.state(im);
    CHECK(si && si->error.empty() && si->outputs[0].size() == 1);
    if (si && si->outputs[0].size() == 1) {
        const auto* c = model::contentOf(si->outputs[0][0]);
        CHECK(c && model::applyContent(model, *c));
        const dn::BlockDefinition* def = model.blockNamed("dnurbs_72h_bake");
        CHECK(def && def->linked && def->linkedFile == path && def->members.size() == 3);
    }
    std::filesystem::remove(path);
}

TEST(generative_72h_8_words)
{
    const auto& w = kindlib::generativeWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int n = 0;
    const std::set<std::string> mine = {"agg.aggregate", "gen.phyllotaxis", "gen.ifs", "gen.attractor", "agent.flock", "agent.crawl",
                                        "agent.bundle", "lattice.conformal", "sdf.tpms_infill", "tween.curves", "tween.meshes", "tween.values",
                                        "shape.rect_area", "shape.ellipse_area", "numbers.share", "numbers.round_to", "model.objects_by_key", "model.bake_file"};
    for (const NodeKind& k : nodeKinds()) {
        if (!mine.count(k.key)) continue;
        ++n;
        bool ok = has(k.name) && has(k.category) && !kindDescription(k.key).empty();
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        for (const Port& p : k.inputs)
            if (p.choices)
                for (const auto& [v, label] : p.choices()) ok = ok && has(label);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        CHECK(std::find(basicCategories().begin(), basicCategories().end(), k.category) != basicCategories().end());
    }
    CHECK(n == 18);
}
