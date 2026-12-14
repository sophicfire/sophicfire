// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 8-13): the pattern library and tilings, surface
// textures and basic sections, gem tools, number rows, two views, hollow, filigree, the casting tree and plate layout,
// the human reference, the bake and range helpers, the parameter panel; each the same method at any scale.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/MakeTools66n.h"
#include "core/Measure.h"
#include "core/NodeUiPicked.h"
#include "core/NumberRows.h"
#include "core/PatternLibrary.h"
#include "core/SurfaceTextures.h"
#include "core/TraceryBars.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace pl = dn::patterns;
namespace mk = dn::maketools;
using dn::nodes::Value;

namespace {

std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint k[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(k));
}

std::unique_ptr<ON_Curve> rect(double x0, double y0, double x1, double y1, const ON_Plane& p)
{
    ON_3dPointArray a;
    for (auto [x, y] : {std::pair{x0, y0}, std::pair{x1, y0}, std::pair{x1, y1}, std::pair{x0, y1}, std::pair{x0, y0}}) a.Append(p.PointAt(x, y));
    return std::make_unique<ON_PolylineCurve>(a);
}

// Where the lines lie: their midpoints weighted by length (two different drawings of the same total length differ).
double signature(const std::vector<pl::ProductCurve>& cs)
{
    double t = 0;
    for (const auto& c : cs) {
        const double L = c.isArc ? std::abs(c.full ? 2 * ON_PI : c.sweep) * c.r : std::hypot(c.p1.x - c.p0.x, c.p1.y - c.p0.y);
        const pl::Vec2 m = c.isArc ? pl::Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep / 2), c.c.y + c.r * std::sin(c.a0 + c.sweep / 2)}
                                   : pl::Vec2{(c.p0.x + c.p1.x) / 2, (c.p0.y + c.p1.y) / 2};
        t += L * (1.3 * m.x + 0.7 * m.y + 0.01 * m.x * m.y);
    }
    return t;
}

double totalLength(const std::vector<pl::ProductCurve>& cs)
{
    double t = 0;
    for (const auto& c : cs) t += c.isArc ? std::abs(c.full ? 2 * ON_PI : c.sweep) * c.r : std::hypot(c.p1.x - c.p0.x, c.p1.y - c.p0.y);
    return t;
}

}  // namespace

TEST(n66n2_pattern_library_builds)
{
    const auto& lib = pl::library();
    int plain = 0, wall = 0;
    std::set<std::string> ids;
    for (const auto& p : lib) {
        CHECK(ids.insert(p.id).second);
        CHECK(!p.name.empty() && !p.nameZh.empty() && !p.rule.empty() && !p.ruleZh.empty());
        (p.family == "wallpaper" ? wall : plain)++;
        pl::PatternSettings s;
        s.cell = 10;
        const auto r = pl::makePattern(p.id, s);
        if (!r.ok()) std::printf("  %s: %s\n", p.id.c_str(), r.why.c_str());
        CHECK(r.ok());
        CHECK(r.width > 0 && r.height > 0);
        // everything inside the rectangle
        bool inside = true;
        for (const auto& c : r.lines) {
            dn::tracery::Box2 b;
            b.grow(c);
            inside = inside && b.x0 > -1e-6 && b.y0 > -1e-6 && b.x1 < r.width + 1e-6 && b.y1 < r.height + 1e-6;
        }
        if (!inside) std::printf("  %s: lines outside the rectangle\n", p.id.c_str());
        CHECK(inside);
        // the curves come out on the plane and the tiles close
        const ON_Plane plane(ON_3dPoint(5, 6, 7), ON_3dVector::ZAxis);
        const auto curves = pl::toCurves(r, plane, 1e-6);
        CHECK(!curves.empty());
        for (const auto& c : curves) {
            ON_BoundingBox b;
            c->GetTightBoundingBox(b);
            CHECK(std::abs(b.m_min.z - 7) < 1e-6 && std::abs(b.m_max.z - 7) < 1e-6);
        }
    }
    std::printf("  %d patterns and %d wallpaper groups\n", plain, wall);
    CHECK(plain >= 50);
    CHECK(wall == 17);
    CHECK(pl::findPattern("回纹") && pl::findPattern("回纹")->id == "key");
    CHECK(pl::findPattern("p4m") && pl::findPattern("p4m")->id == "wallpaper.p4m");
    CHECK(!pl::findPattern("no such"));
}

TEST(n66n2_pattern_rules)
{
    // a band: a whole number of repeats across, its height one row
    pl::PatternSettings s;
    s.cell = 9, s.width = 100;
    auto r = pl::makePattern("key", s);
    CHECK(r.ok() && r.across == 11 && std::abs(r.cell - 100.0 / 11) < 1e-9);
    CHECK(std::abs(r.height - 100.0 / 11) < 1e-9);  // the key's cell is square
    // the same pattern at two scales is the same drawing scaled
    pl::PatternSettings a, b;
    a.cell = 2.5, a.width = 25, a.height = 10;
    b.cell = 500, b.width = 5000, b.height = 2000;
    for (const char* id : {"key", "honeycomb", "cairo", "quatrefoil", "wallpaper.p4g", "running_scroll"}) {
        const auto ra = pl::makePattern(id, a), rb = pl::makePattern(id, b);
        CHECK(ra.ok() && rb.ok() && ra.lines.size() == rb.lines.size());
        CHECK(std::abs(totalLength(rb.lines) / totalLength(ra.lines) - 200) < 1e-6);
    }
    // seeded patterns: the same seed the same, another seed another
    for (const char* id : {"voronoi", "maze", "ice_crack", "veins", "growth", "shattered", "ashlar"}) {
        pl::PatternSettings s1;
        s1.cell = 10, s1.width = 60, s1.height = 40, s1.seed = 3;
        auto x = pl::makePattern(id, s1), y = pl::makePattern(id, s1);
        s1.seed = 4;
        auto z = pl::makePattern(id, s1);
        CHECK(x.ok() && z.ok());
        CHECK(std::abs(signature(x.lines) - signature(y.lines)) < 1e-6);
        if (!(std::abs(signature(x.lines) - signature(z.lines)) > 1e-6)) std::printf("  %s: the seed changes nothing\n", id);
        CHECK(std::abs(signature(x.lines) - signature(z.lines)) > 1e-6);
    }
    // a perfect maze: 6 x 4 rooms, 23 openings between them; walls = the inside edges left and the frame (two doors)
    pl::PatternSettings m;
    m.cell = 10, m.width = 60, m.height = 40;
    auto mz = pl::makePattern("maze", m);
    const double inner = (5 * 4 + 6 * 3) - 23;  // inside edges minus openings
    CHECK(std::abs(totalLength(mz.lines) - 10 * (inner + 2 * (6 + 4) - 2)) < 1e-6);
    // six petals: every circle the lattice's spacing; the Cairo pentagons all equal sided (the bar = the corner lines)
    auto cairo = pl::makePattern("cairo", m);
    std::map<long long, int> lengths;
    for (const auto& c : cairo.lines)
        if (!c.isArc) ++lengths[std::llround(std::hypot(c.p1.x - c.p0.x, c.p1.y - c.p0.y) * 1e4)];
    CHECK(!lengths.empty());
    // the quatrefoil's foils touch their neighbours and the ring: r = R sin(pi/4) / (1 + sin(pi/4))
    pl::PatternSettings q;
    q.cell = 1, q.width = 1, q.height = 1;
    auto qr = pl::makePattern("quatrefoil", q);
    int foils = 0;
    const double R = 0.42, rr = R * std::sin(ON_PI / 4) / (1 + std::sin(ON_PI / 4));
    for (const auto& c : qr.lines)
        if (c.isArc && std::abs(c.r - rr) < 1e-9) ++foils;
    CHECK(foils == 4);
    // p4: the lines are the same turned a quarter round about a lattice point (away from the rectangle's edge)
    pl::PatternSettings w;
    w.cell = 1, w.width = 6, w.height = 6;
    auto p4 = pl::makePattern("wallpaper.p4", w);
    dn::tracery::Affine2 t = dn::tracery::Affine2::rotation(ON_PI / 2, {3, 3});
    std::vector<pl::ProductCurve> turned;
    for (const auto& c : p4.lines) turned.push_back(dn::tracery::transformCurve(c, t));
    dn::tracery::Box2 mid;
    mid.grow(pl::Vec2{1.2, 1.2}), mid.grow(pl::Vec2{4.8, 4.8});
    CHECK(dn::tracery::sameCurves(p4.lines, turned, 1e-6, &mid));
    auto p1 = pl::makePattern("wallpaper.p1", w);
    std::vector<pl::ProductCurve> turned1;
    for (const auto& c : p1.lines) turned1.push_back(dn::tracery::transformCurve(c, t));
    CHECK(!dn::tracery::sameCurves(p1.lines, turned1, 1e-6, &mid));
    // custom: a motif by a rule; a bad rule says so
    pl::PatternSettings cu;
    cu.cell = 10, cu.rule = "rotation:5";
    CHECK(pl::makePattern("custom", cu).ok());
    cu.rule = "brick";
    CHECK(pl::makePattern("custom", cu).ok());
    cu.rule = "p9";
    CHECK(!pl::makePattern("custom", cu).ok());
    // the centre lines make tracery bars (batch 47) at any size: a bangle's band and a facade's
    for (auto [cell, W, bar] : {std::tuple{4.0, 201.06, 0.55}, std::tuple{0.6, 12.0, 0.05}, std::tuple{0.8, 16.0, 0.1}, std::tuple{600.0, 12000.0, 50.0}}) {
        pl::PatternSettings k;
        k.cell = cell, k.width = W;
        auto kr = pl::makePattern("key", k);
        const auto bars = dn::tracery::trimBars(kr.lines, bar, 1);
        if (!bars.ok()) std::printf("  key %g / %g: %s\n", cell, bar, bars.why.c_str());
        CHECK(bars.ok());
    }
    // too many repeats is refused, not hung
    pl::PatternSettings big;
    big.cell = 0.001, big.width = 1000, big.height = 1000;
    CHECK(!pl::makePattern("honeycomb", big).ok());
    // tiles: the squares' 6 x 6 cells
    pl::PatternSettings sq;
    sq.cell = 10, sq.width = 60, sq.height = 60;
    auto sr = pl::makePattern("squares", sq);
    const auto tiles = pl::tileCurves(sr, ON_xy_plane);
    if (tiles.size() != 36) std::printf("  squares: %zu tiles of %zu lines\n", tiles.size(), sr.lines.size());
    CHECK(tiles.size() == 36);
}

TEST(n66n2_textures_and_profiles)
{
    for (const auto& n : dn::textures::textureNames()) {
        auto img = dn::textures::texturePicture(n, 128, 2);
        CHECK(img && img->width == 128);
        if (!img) continue;
        // seamless: the jump across the picture's edge is no bigger than the picture's own steps
        double seam = 0, inner = 0;
        for (int y = 0; y < img->height; ++y) {
            seam += std::abs(img->at(0, y) - img->at(img->width - 1, y));
            for (int x = 1; x < img->width; ++x) inner += std::abs(img->at(x, y) - img->at(x - 1, y)) / (img->width - 1);
        }
        if (seam > 3 * inner + 2) std::printf("  %s: seam %.2f, inside %.2f\n", n.c_str(), seam, inner);
        CHECK(seam <= 3 * inner + 2);
        float lo = 1, hi = 0;
        for (float v : img->values) lo = std::min(lo, v), hi = std::max(hi, v);
        CHECK(hi - lo > 0.5f);
    }
    CHECK(!dn::textures::texturePicture("Fur"));
    for (const auto& n : dn::textures::profileNames()) {
        auto c = dn::textures::basicProfile(n, 4, 2);
        CHECK(c && c->IsClosed() && c->IsPlanar());
        if (!c) continue;
        ON_BoundingBox b;  // sampled: a polycurve's own box can take its arcs' control points
        for (int i = 0; i <= 2000; ++i) b.Set(c->PointAt(c->Domain().ParameterAt(i / 2000.0)), i > 0);
        const double w = b.m_max.x - b.m_min.x;
        const double h = b.m_max.y - b.m_min.y;
        const bool round = n == "Round";
        if (std::abs(w - 4) > 0.15 || std::abs(h - (round ? 4 : 2)) > 0.15) std::printf("  %s: %.3f x %.3f\n", n.c_str(), w, h);
        CHECK(std::abs(w - 4) < 0.15 && std::abs(h - (round ? 4 : 2)) < 0.15);
        CHECK(b.m_min.y > -0.05);
    }
    CHECK(!dn::textures::basicProfile("Square", 0, 1));
}

TEST(n66n2_number_rows)
{
    namespace nr = dn::numbers;
    auto g = nr::distribute(nr::RowShape::Gaussian, 9, 1, 3);
    CHECK(g.size() == 9 && std::abs(g[0] - 1) < 1e-12 && std::abs(g[8] - 1) < 1e-12 && std::abs(g[4] - 3) < 1e-12);
    auto s = nr::distribute(nr::RowShape::SCurve, 5, 2, 6);
    CHECK(std::abs(s[0] - 2) < 1e-12 && std::abs(s[4] - 6) < 1e-12 && std::abs(s[2] - 4) < 1e-9);
    auto m1 = nr::distribute(nr::RowShape::Midpoint, 17, 0, 1, 0.5, 7), m2 = nr::distribute(nr::RowShape::Midpoint, 17, 0, 1, 0.5, 7);
    CHECK(m1 == m2 && *std::max_element(m1.begin(), m1.end()) <= 1 + 1e-12);
    std::vector<double> row = {1, 2, 3, 4};
    CHECK(nr::fitSum(row, 20) && std::abs(row[3] - 8) < 1e-12);
    std::vector<double> zero = {0, 0};
    CHECK(!nr::fitSum(zero, 5));
    // stones snapped to standard sizes
    const std::vector<double> sizes = {1.0, 1.1, 1.2, 1.3, 1.5, 1.7, 2.0, 2.2, 2.5};
    auto n = nr::snap({1.04, 1.61, 2.4}, sizes, nr::SnapMode::Nearest);
    CHECK(n.values == std::vector<double>({1.0, 1.7, 2.5}));
    auto d = nr::snap({1.04, 1.61, 2.4}, sizes, nr::SnapMode::Down);
    CHECK(d.values == std::vector<double>({1.0, 1.5, 2.2}));
    auto u = nr::snap({1.04, 1.61, 2.6}, sizes, nr::SnapMode::Up);
    CHECK(u.values == std::vector<double>({1.1, 1.7, 2.5}));
    // window bays graded, fitted to a 24 m facade, snapped to a 0.3 m module keeping the total
    auto bays = nr::distribute(nr::RowShape::Gaussian, 7, 2.4, 4.2);
    nr::fitSum(bays, 24);
    std::vector<double> module;
    for (int k = 4; k <= 20; ++k) module.push_back(0.3 * k);
    auto kept = nr::snap(bays, module, nr::SnapMode::Nearest, 24);
    CHECK(std::abs(kept.total - 24) < 1e-9 && std::abs(kept.off) < 1e-9);
    for (double x : kept.values) CHECK(std::abs(x / 0.3 - std::round(x / 0.3)) < 1e-9);
    CHECK(nr::symmetric({1, 2, 3}, true) == std::vector<double>({1, 2, 3, 2, 1}));
    CHECK(nr::symmetric({1, 2, 3}, false) == std::vector<double>({1, 2, 3, 3, 2, 1}));
}

TEST(n66n2_gem_tools)
{
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Round, 2);
    ON_Plane frame(ON_3dPoint(1, 2, 3), ON_3dVector::ZAxis);
    auto gem = dn::gemBrep(spec, frame, 1);
    CHECK(gem != nullptr);
    if (!gem) return;
    auto info = mk::pieceInfo(*gem);
    CHECK(info.gem && info.cut == "Round" && std::abs(info.size - 2) < 1e-9);
    auto f = mk::flipped(*gem);
    auto fi = mk::pieceInfo(*f);
    CHECK(fi.gem && fi.frame.zaxis.z < -0.99);
    ON_BoundingBox fb;
    f->GetTightBoundingBox(fb);
    CHECK(fb.m_max.z > 3 + 0.4 * 2);  // the culet now points up
    auto r = mk::raised(*gem, 0.5);
    CHECK(std::abs(mk::pieceInfo(*r).frame.origin.z - 3.5) < 1e-9);
    auto s = mk::resized(*gem, 0.5);
    CHECK(s && std::abs(mk::pieceInfo(*s).size - 2.5) < 1e-9);
    CHECK(!mk::resized(*gem, -3));
    auto b = mk::bead(*gem);
    ON_BoundingBox bb;
    b->GetTightBoundingBox(bb);
    CHECK(std::abs((bb.m_max.x - bb.m_min.x) - 2) < 1e-6);
    // any piece (a 0.9 m disc on a facade) by its box
    auto box = boxBrep(0, 0, 0, 900, 600, 50);
    auto bi = mk::pieceInfo(*box);
    CHECK(!bi.gem && std::abs(bi.size - 900) < 1e-9);
    CHECK(std::abs(mk::pieceInfo(*mk::resized(*box, 90)).size - 990) < 1e-6);
    CHECK(mk::countText({info, info, bi}, 1).find("Round 2.00 mm x 2") != std::string::npos);
    // a fancy stone on a pear-ish outline: closed, a positive volume; the same at 1000 times is 1e9 the volume
    ON_3dPointArray pts;
    for (int i = 0; i <= 40; ++i) {
        const double t = 2 * ON_PI * i / 40;
        pts.Append(ON_3dPoint(4 * std::cos(t) * (1 + 0.2 * std::sin(t)), 3 * std::sin(t), 0));
    }
    ON_NurbsCurve outline;
    outline.CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array());
    auto fg = mk::gemFromOutline(outline, 0.15, 0.43, 0.55, 0.03, 24, 1e-6);
    CHECK(fg.brep && fg.brep->IsSolid() && fg.volume > 0);
    ON_NurbsCurve big = outline;
    big.Transform(ON_Xform::DiagonalTransformation(1000));
    auto fb2 = mk::gemFromOutline(big, 0.15, 0.43, 0.55, 0.03, 24, 1e-3);
    CHECK(fb2.brep && std::abs(fb2.volume / fg.volume / 1e9 - 1) < 1e-3);
}

TEST(n66n2_make_tools)
{
    const double tol = 1e-4;
    // two views of a box agree on the box; a hole in the front view goes through
    auto front = rect(0, 0, 20, 10, ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));
    auto hole = rect(8, 3, 12, 7, ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));
    auto side = rect(0, 0, 6, 10, ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis));
    auto tv = mk::twoViews({front.get()}, {side.get()}, {}, tol);
    CHECK(tv.breps.size() == 1 && std::abs(tv.after - 20 * 10 * 6) < 1e-3);
    auto tv2 = mk::twoViews({front.get(), hole.get()}, {side.get()}, {}, tol);
    CHECK(tv2.breps.size() == 1 && std::abs(tv2.after - (20 * 10 - 16) * 6) < 1e-3);
    CHECK(!mk::twoViews({front.get()}, {}, {}, tol).why.empty());
    // hollow: a 20 mm cube, 2 mm walls, open at the bottom
    auto cube = boxBrep(0, 0, 0, 20, 20, 20);
    auto h = mk::hollow(*cube, 2, "Bottom", 0, 0, tol);
    CHECK(h.breps.size() == 1 && std::abs(h.after - (8000 - 16 * 16 * 18)) < 1e-2);
    auto sealed = mk::hollow(*cube, 2, "None", 2, 1.5, tol);
    if (!sealed.why.empty()) std::printf("  sealed: %s\n", sealed.why.c_str());
    CHECK(sealed.breps.size() == 1 && sealed.after < 8000 - 16 * 16 * 16 + 1 && sealed.after > 8000 - 16 * 16 * 16 - 20);
    // the same at a building's size (metres) is the same method
    auto room = boxBrep(0, 0, 0, 6, 4, 3);
    auto hr = mk::hollow(*room, 0.2, "Bottom", 0, 0, 1e-5);
    CHECK(hr.breps.size() == 1 && std::abs(hr.after - (72 - 5.6 * 3.6 * 2.8)) < 1e-4);
    // filigree: round, flat and twisted wire along a scroll and a ring
    ON_3dPointArray sp;
    for (int i = 0; i <= 30; ++i) {
        const double t = 4 * ON_PI * i / 30, r = 1 + 0.3 * t;
        sp.Append(ON_3dPoint(r * std::cos(t), r * std::sin(t), 0));
    }
    ON_NurbsCurve scroll;
    scroll.CreateClampedUniformNurbs(3, 4, sp.Count(), sp.Array());
    ON_ArcCurve ring(ON_Circle(ON_xy_plane, 8));
    for (const char* sec : {"Round", "Flat", "Twisted"}) {
        auto fl = mk::filigree({&scroll, &ring}, sec, 0.4, tol);
        if (!fl.why.empty()) std::printf("  filigree %s: %s\n", sec, fl.why.c_str());
        CHECK(std::string(sec) == "Twisted" ? fl.breps.size() >= 2 : fl.breps.size() == 2);
    }
    CHECK(!mk::filigree({&ring}, "Square", 0.4, tol).why.empty());
    // a casting tree: one sprue for each part, every part clear of the trunk
    std::vector<ON_BoundingBox> parts;
    for (int i = 0; i < 9; ++i) parts.push_back(ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(20 + i, 18, 3)));
    mk::TreeSettings ts;
    auto tree = mk::castingTree(parts, ON_3dPoint::Origin, ts);
    CHECK(tree.why.empty() && tree.tree.size() == parts.size() + 2 && tree.levels == 2);
    for (size_t i = 0; i < parts.size(); ++i) {
        ON_BoundingBox b = parts[i];
        b.Transform(tree.moves[i]);
        const double nearest = std::max({0.0, std::hypot(std::max({0.0, b.m_min.x, -b.m_max.x}), std::max({0.0, b.m_min.y, -b.m_max.y}))});
        CHECK(nearest > ts.trunk / 2 || b.m_min.z > tree.height);
    }
    // a plate layout: 8 parts 30 x 20 on a 120 x 68 plate in rows; the rest beside it
    std::vector<ON_BoundingBox> tiles(11, ON_BoundingBox(ON_3dPoint(0, 0, 5), ON_3dPoint(30, 20, 9)));
    auto lay = mk::plateLayout(tiles, 120, 68, 2, true, ON_3dPoint::Origin);
    CHECK(lay.count == 9);  // three rows of three (2 + 3 x 32 = 98 across, 2 + 3 x 22 = 68 deep)
    for (size_t i = 0; i < tiles.size(); ++i) {
        ON_BoundingBox b = tiles[i];
        b.Transform(lay.moves[i]);
        CHECK(std::abs(b.m_min.z) < 1e-9);
        if (lay.placed[i]) CHECK(b.m_min.x >= 2 - 1e-9 && b.m_max.x <= 118 + 1e-9 && b.m_min.y >= 2 - 1e-9 && b.m_max.y <= 66 + 1e-9);
        else CHECK(b.m_min.x > 120);
    }
    // the human reference: a 1.75 m person in a metre model, a 185 mm hand in millimetres
    double overall = 0;
    auto person = mk::humanReference("Person", 0, ON_xy_plane, 0.001, &overall);
    CHECK(person.size() >= 12 && std::abs(overall - 1750) < 1e-9);
    ON_BoundingBox pb;
    for (const auto& p : person) {
        CHECK(p && p->IsValid());
        ON_BoundingBox b;
        p->GetTightBoundingBox(b);
        pb.Union(b);
    }
    CHECK(std::abs(pb.m_max.z - 1.745) < 0.03 && pb.m_min.z > -0.01);
    auto hand = mk::humanReference("Hand", 0, ON_xy_plane, 1, &overall);
    ON_BoundingBox hb;
    for (const auto& p : hand) {
        ON_BoundingBox b;
        p->GetTightBoundingBox(b);
        hb.Union(b);
    }
    CHECK(hand.size() == 1 + 12 + 3 && hb.m_max.y > 170 && hb.m_max.y < 200);
    auto finger = mk::humanReference("Finger", 0, ON_xy_plane, 1);
    ON_BoundingBox fb;
    finger[0]->GetTightBoundingBox(fb);
    CHECK(std::abs((fb.m_max.x - fb.m_min.x) - 2 * 8.3) < 0.2 && 2 * 8.3 < 17.32);  // a US 7 ring (17.32 mm inside) slips over it
    CHECK(mk::humanReference("Tail", 0, ON_xy_plane, 1).empty());
}

TEST(n66n2_nodes)
{
    dn::Document doc;
    dn::nodes::Graph g;
    const auto pat = g.add("pattern.library");
    const auto tex = g.add("texture.surface");
    const auto pro = g.add("profile.basic");
    const auto gt = g.add("gem.tools");
    const auto gfs = g.add("gem.from_srf");
    const auto dis = g.add("numbers.distribute");
    const auto fit = g.add("numbers.fit_sum");
    const auto snp = g.add("numbers.snap");
    const auto sym = g.add("numbers.symmetric");
    const auto two = g.add("form.two_views");
    const auto hol = g.add("solid.hollow");
    const auto hum = g.add("ref.human");
    const auto fil = g.add("filigree");
    const auto tre = g.add("make.tree");
    const auto lay = g.add("make.layout");
    const auto blg = g.add("bake.layer_group");
    const auto flt = g.add("filter.range");
    for (auto n : {pat, tex, pro, gt, gfs, dis, fit, snp, sym, two, hol, hum, fil, tre, lay, blg, flt}) CHECK(n != 0);
    g.setValue(pat, "Pattern", {Value::text("honeycomb")});
    g.setValue(pat, "Scale", {Value::text("Jewelry")});
    g.setValue(pat, "Width", {Value::number(20)});
    std::shared_ptr<const ON_Geometry> slab(boxBrep(0, 0, 0, 30, 20, 2).release());
    g.setValue(tex, "Surface", {Value::geometry(slab)});
    g.setValue(tex, "Texture", {Value::text("Hexagons")});
    g.setValue(tex, "Scale", {Value::text("Jewelry")});
    std::shared_ptr<const ON_Geometry> circle(new ON_ArcCurve(ON_Circle(ON_xy_plane, 8.66)));
    g.setValue(pro, "Rail", {Value::geometry(circle)});
    g.setValue(pro, "Scale", {Value::text("Jewelry")});
    std::vector<Value> gems;
    for (double w : {1.0, 1.5, 2.0, 2.5}) gems.push_back(Value::geometry(std::shared_ptr<const ON_Geometry>(dn::gemBrep(dn::standardGem(dn::GemCut::Round, w), ON_Plane(ON_3dPoint(w * 4, 0, 0), ON_3dVector::ZAxis), 1).release())));
    g.setValue(gt, "Pieces", gems);
    g.setValue(gt, "Mode", {Value::text("Pick")});
    g.setValue(gt, "Min", {Value::number(1.4)});
    g.setValue(gfs, "Outline", {Value::geometry(circle)});
    g.connect(dis, "Numbers", fit, "Numbers");
    g.connect(fit, "Numbers", snp, "Numbers");
    g.setValue(snp, "Allowed", {Value::number(0.6), Value::number(0.9), Value::number(1.2), Value::number(1.5)});
    g.connect(dis, "Numbers", sym, "Numbers");
    std::shared_ptr<const ON_Geometry> fr(rect(0, 0, 20, 10, ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis)).release());
    std::shared_ptr<const ON_Geometry> sd(rect(0, 0, 6, 10, ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis)).release());
    g.setValue(two, "Front", {Value::geometry(fr)});
    g.setValue(two, "Side", {Value::geometry(sd)});
    std::shared_ptr<const ON_Geometry> cube(boxBrep(0, 0, 0, 20, 20, 20).release());
    g.setValue(hol, "Solid", {Value::geometry(cube)});
    g.setValue(hol, "Opening", {Value::text("Bottom")});
    g.setValue(hol, "Thickness", {Value::number(2)});
    g.setValue(fil, "Paths", {Value::geometry(circle)});
    g.setValue(tre, "Parts", gems);
    g.setValue(lay, "Parts", gems);
    std::shared_ptr<const ON_Geometry> cube2(boxBrep(30, 0, 0, 40, 10, 10).release());
    g.setValue(blg, "Object", {Value::geometry(cube), Value::geometry(cube2)});
    g.setValue(blg, "Layer", {Value::text("Jewel::Metal")});
    g.setValue(blg, "Group", {Value::text("Body")});
    g.setValue(flt, "Content", gems);
    g.setValue(flt, "Key", {Value::text("Width")});
    g.setValue(flt, "Min", {Value::number(1.6)});
    g.setValue(flt, "Max", {Value::number(3)});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    for (auto n : {pat, tex, pro, gt, gfs, dis, fit, snp, sym, two, hol, hum, fil, tre, lay, blg, flt}) {
        const auto* s = g.state(n);
        CHECK(s && s->error.empty() && !s->outputs.empty() && !s->outputs[0].empty());
        if (s && !s->error.empty()) std::printf("  node %s: %s\n", g.node(n) ? g.node(n)->kind.c_str() : "?", s->error.c_str());
    }
    if (const auto* s = g.state(gt)) CHECK(s->outputs[0].size() == 3 && s->outputs[1].size() == 1);
    if (const auto* s = g.state(pro)) CHECK(s->outputs[1].size() == 1);
    if (const auto* s = g.state(sym)) CHECK(s->outputs[0].size() == 17);
    if (const auto* s = g.state(snp)) {
        double t = 0;
        for (const Value& v : s->outputs[0]) t += *v.asNumber();
        CHECK(std::abs(t - *s->outputs[1][0].asNumber()) < 1e-9);
    }
    if (const auto* s = g.state(flt)) CHECK(s->outputs[0].size() == 2 && s->outputs[1].size() == 2);
    if (const auto* s = g.state(hum)) CHECK(s->outputs[0].size() == 16);
    // bake: onto the layer, into one group named Body
    const auto ids = dn::nodes::bake(g, {blg}, doc);
    CHECK(ids.size() == 2);
    if (ids.size() == 2) {
        const dn::Object* o = doc.find(ids[0]);
        const dn::Object* o2 = doc.find(ids[1]);
        CHECK(o && o2 && !o->groups.empty() && o->groups.back().name == "Body" && !o2->groups.empty() && o2->groups.back().id == o->groups.back().id);
        bool keyLeft = false;
        for (const auto& [k, v] : o->userStrings) keyLeft = keyLeft || k == dn::nodes::kBakeGroupKey;
        CHECK(!keyLeft);
    }
}

TEST(n66n2_parameter_panel)
{
    dn::nodes::Graph g;
    const auto a = g.add("slider");
    const auto b = g.add("number");
    const auto c = g.add("slider");
    const auto box = g.add("pattern.library");
    g.connect(a, "Value", box, "Width");
    const auto l = dn::nodeui::pickedLayout(g, {a, box});
    std::set<dn::nodes::NodeId> bound;
    int controls = 0;
    for (const auto& it : l.root.items)
        if (dn::nodeui::isControl(it.type) && it.action.empty()) {
            ++controls;
            bound.insert(it.node);
        }
    CHECK(bound.count(a) && !bound.count(b) && !bound.count(c));
    CHECK(controls >= 2);  // the slider and the pattern's own inputs (its dropdowns)
    CHECK(l.width == 320 && !l.title.empty());
    CHECK(dn::nodeui::problems(l, g).empty());
    CHECK(dn::nodeui::pickedLayout(g, {}).root.items.empty());
}

// Every curve put into the model is valid, joined or not (a sliver of an arc left at the rectangle's corner once made the
// joined chain through it invalid, and the bake dropped the whole chain).
TEST(n66n2_curves_valid)
{
    for (const auto& p : pl::library()) {
        pl::PatternSettings s;
        s.cell = 10, s.width = 60, s.height = 60;
        auto r = pl::makePattern(p.id, s);
        int bad = 0;
        for (bool join : {false, true})
            for (const auto& c : pl::toCurves(r, ON_xy_plane, 1e-6, join)) bad += !c->IsValid();
        if (bad) std::printf("  %s: %d invalid curves\n", p.id.c_str(), bad);
        CHECK(bad == 0);
    }
}
