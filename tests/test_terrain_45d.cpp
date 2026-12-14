// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45D (docs/commands/procedural_architecture.md, "45D 地形"): heightfield terrain. Contours and survey points give a
// surface through their heights; terraces land on their steps; a pad on a symmetric slope balances cut and fill; erosion
// stays within the old heights; masks by slope, height and distance; contours on a plane are where they should be; roads
// follow the ground and buildings sit on it; the node kinds in a graph feeding Scatter on Surface; a 500 x 500 grid's
// timings.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;
namespace tf = dn::tfield;
using dn::Terrain;

namespace {

std::vector<ON_2dPoint> box2(double x0, double y0, double x1, double y1)
{
    return {ON_2dPoint(x0, y0), ON_2dPoint(x1, y0), ON_2dPoint(x1, y1), ON_2dPoint(x0, y1)};
}

double secondsSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// A round hill: height h(r) = 8 * exp(-(r / 30)^2), its contours every metre as circles.
double hill(double r) { return 8 * std::exp(-(r / 30) * (r / 30)); }

std::vector<std::unique_ptr<ON_Curve>> hillContours()
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (int lv = 1; lv <= 7; ++lv) {
        const double r = 30 * std::sqrt(std::log(8.0 / lv));
        ON_Circle c(ON_Plane(ON_3dPoint(0, 0, lv), ON_3dVector::ZAxis), r);
        auto nc = std::make_unique<ON_NurbsCurve>();
        c.GetNurbForm(*nc);
        out.push_back(std::move(nc));
    }
    return out;
}

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    explicit Run(const std::string& request)
    {
        model.setUnits(ON::LengthUnitSystem::Meters);  // card 46A: drawn in metres; lengths are the model's units
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeId n = findNamedNode(g, name);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(findNamedNode(g, name));
        return s ? s->error : "no state";
    }
};

}  // namespace

TEST(t45d_1_contours_reproduce_heights)
{
    const auto curves = hillContours();
    std::vector<const ON_Curve*> cs;
    for (const auto& c : curves) cs.push_back(c.get());
    tf::FitSettings s;
    s.cell = 1;
    s.margin = 5;
    std::string why;
    const auto t = tf::fromContours(cs, s, &why);
    CHECK(t.has_value());
    if (!t) return std::printf("    %s\n", why.c_str()), void();
    // every contour: 200 points round it, the surface's height there
    double worst = 0, sum = 0;
    int n = 0;
    for (int lv = 1; lv <= 7; ++lv) {
        const double r = 30 * std::sqrt(std::log(8.0 / lv));
        for (int k = 0; k < 200; ++k) {
            const double a = 2 * ON_PI * k / 200;
            const double e = std::fabs(t->heightAt(r * std::cos(a), r * std::sin(a)) - lv);
            worst = std::max(worst, e), sum += e, ++n;
        }
    }
    std::printf("    contours: %d x %d grid, error on the contours: worst %.4f m, mean %.4f m\n", t->nx, t->ny, worst, sum / n);
    CHECK(worst < 0.1);
    CHECK(sum / n < 0.03);
    // between the contours the surface is smooth and close to the hill (not flat terraces between lines)
    double between = 0;
    for (int k = 0; k < 100; ++k) {
        const double r = 5 + 30.0 * k / 100;
        between = std::max(between, std::fabs(t->heightAt(r, 0) - hill(r)));
    }
    std::printf("    between the contours (r 5..35): worst %.3f m off the true hill\n", between);
    CHECK(between < 0.35);
    // grid spacing and extent: the contours' extent plus the margin
    CHECK(std::fabs(t->dx - 1) < 0.05);
    CHECK(t->x0 < -45);
}

TEST(t45d_2_points_plane_and_mesh)
{
    // survey points on a tilted plane give the plane back (the spline's smoothest surface through a plane is the plane)
    std::vector<ON_3dPoint> pts;
    for (int k = 0; k < 40; ++k) {
        const double x = std::fmod(k * 37.3, 80), y = std::fmod(k * 53.9, 60);
        pts.emplace_back(x, y, 3 + 0.2 * x - 0.1 * y);
    }
    pts.emplace_back(0, 0, 3), pts.emplace_back(80, 60, 3 + 16 - 6), pts.emplace_back(80, 0, 19), pts.emplace_back(0, 60, -3);
    tf::FitSettings s;
    s.cell = 2;
    s.tension = 0;
    std::string why;
    const auto t = tf::fromPoints(pts, s, &why);
    CHECK(t.has_value());
    if (!t) return;
    double worst = 0;
    for (int j = 0; j < t->ny; ++j)
        for (int i = 0; i < t->nx; ++i) {
            const ON_3dPoint p = t->point(i, j);
            worst = std::max(worst, std::fabs(p.z - (3 + 0.2 * p.x - 0.1 * p.y)));
        }
    std::printf("    points on a plane: worst %.2e\n", worst);
    CHECK(worst < 0.02);
    // too few points, points on a line
    CHECK(!tf::fromPoints(std::vector<ON_3dPoint>{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 1, 1)}, s, &why));
    CHECK(!tf::fromPoints(std::vector<ON_3dPoint>{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 1), ON_3dPoint(2, 0, 2)}, s, &why));
    // a mesh: its own heights where it covers the grid
    ON_Mesh m;
    m.SetVertex(0, ON_3dPoint(0, 0, 1)), m.SetVertex(1, ON_3dPoint(20, 0, 3)), m.SetVertex(2, ON_3dPoint(20, 20, 5)), m.SetVertex(3, ON_3dPoint(0, 20, 3));
    m.SetQuad(0, 0, 1, 2, 3);
    tf::FitSettings ms;
    ms.cell = 1;
    const auto tm = tf::fromMesh(m, ms, &why);
    CHECK(tm.has_value());
    if (tm) {
        CHECK(tm->nx == 21 && tm->ny == 21);
        CHECK(std::fabs(tm->heightAt(10, 10) - 3) < 1e-6);
        CHECK(std::fabs(tm->heightAt(20, 0) - 3) < 1e-6);
    }
}

TEST(t45d_3_terraces)
{
    auto t = tf::plane(0, 0, 100, 20, 1, 5, 0.1, 90);  // 0 .. 10 m along x
    CHECK(t.has_value());
    if (!t) return;
    const Terrain before = *t;
    tf::terrace(*t, 1, 0);
    CHECK(t->z == before.z);  // sharpness 0: unchanged
    tf::terrace(*t, 1, 1);
    int onStep = 0, total = 0;
    bool monotone = true;
    for (int j = 0; j < t->ny; ++j)
        for (int i = 0; i < t->nx; ++i) {
            const double z = t->at(i, j);
            ++total;
            if (std::fabs(z - std::round(z)) < 1e-9) ++onStep;
            if (i > 0 && z < t->at(i - 1, j) - 1e-12) monotone = false;
            // never more than a step from where it was, never above the next step
            if (z > std::floor(before.at(i, j)) + 1 + 1e-9 || z < std::floor(before.at(i, j)) - 1e-9) monotone = false;
        }
    std::printf("    terraces: %d of %d points on a tread (whole metres)\n", onStep, total);
    CHECK(monotone);
    CHECK(onStep > total * 0.75);
    // treads are flat: the slope on a tread is 0
    std::vector<double> sl, as;
    tf::slopeAspect(*t, sl, as);
    CHECK(sl[t->index(15, 10)] < 1e-6);
}

TEST(t45d_4_pad_cut_equals_fill_on_a_symmetric_slope)
{
    auto t = tf::plane(-50, -50, 100, 100, 1, 0, 0.1, 90);  // z = 0.1 x
    CHECK(t.has_value());
    if (!t) return;
    const Terrain ground = *t;
    tf::Pad pad;
    pad.outline = box2(-10, -10, 10, 10);
    pad.balance = true;
    tf::GradeSettings gs;
    gs.cutRatio = gs.fillRatio = 2;
    Terrain a = ground;
    std::vector<double> dz;
    const auto res = tf::grade(a, {pad}, gs, &dz);
    CHECK(res.size() == 1);
    std::printf("    balanced pad: level %.6f, cut %.3f, fill %.3f m3\n", res[0].level, res[0].cut, res[0].fill);
    CHECK(std::fabs(res[0].level) < 1e-6);
    CHECK(std::fabs(res[0].cut - res[0].fill) < 1e-6 * std::max(1.0, res[0].cut));
    CHECK(res[0].cut > 100);
    // the pad is level
    CHECK(std::fabs(a.heightAt(5, 5)) < 1e-9 && std::fabs(a.heightAt(-9, 3)) < 1e-9);
    // fixed level 0 gives the same; the volumes between grids agree with the pad's own count
    Terrain b = ground;
    pad.balance = false, pad.level = 0;
    const auto r0 = tf::grade(b, {pad}, gs);
    double cut, fill;
    tf::volumes(ground, b, cut, fill);
    CHECK(std::fabs(cut - fill) < 1e-6 * cut);
    CHECK(std::fabs(cut - r0[0].cut) < 1e-6 * cut);
    // analytic check: a pad 20 wide on a 1:10 slope, slopes 1:2 — the cut wedge volume on the pad's own area alone is
    // 20 * (0.1 * 10 * 10 / 2) = 100 m3; the slopes add a little
    CHECK(cut > 100 && cut < 200);
    // slopes no steeper than 1:2 (26.57 degrees) round the pad, and the ground far off untouched
    std::vector<double> sl, as;
    tf::slopeAspect(b, sl, as);
    double steepest = 0;
    for (int j = 0; j < b.ny; ++j)
        for (int i = 0; i < b.nx; ++i) {
            const ON_3dPoint p = b.point(i, j);
            if (std::max(std::fabs(p.x), std::fabs(p.y)) > 11 && std::max(std::fabs(p.x), std::fabs(p.y)) < 40) steepest = std::max(steepest, sl[b.index(i, j)]);
        }
    std::printf("    steepest slope round the pad %.2f degrees (1:2 is 26.57)\n", steepest);
    CHECK(steepest < 26.57 + 0.6);
    CHECK(std::fabs(b.heightAt(-45, 0) - ground.heightAt(-45, 0)) < 1e-12);
    // a higher level: more fill than cut
    Terrain c = ground;
    pad.level = 1;
    const auto r1 = tf::grade(c, {pad}, gs);
    CHECK(r1[0].fill > r1[0].cut);
}

TEST(t45d_5_erosion_stays_bounded)
{
    auto t = tf::plane(0, 0, 120, 120, 1, 10, 0.15, 30);
    CHECK(t.has_value());
    if (!t) return;
    tf::addNoise(*t, 6, 40, 4, 7);
    const Terrain before = *t;
    const double lo = before.lowest(), hi = before.highest();
    tf::ErodeSettings s;
    s.droplets = 30000;
    tf::erode(*t, s);
    double changed = 0, net = 0;
    for (size_t k = 0; k < t->z.size(); ++k) changed = std::max(changed, std::fabs(t->z[k] - before.z[k])), net += t->z[k] - before.z[k];
    std::printf("    erosion: range before %.2f..%.2f, after %.2f..%.2f, largest change %.3f m, net %.1f m3\n", lo, hi, t->lowest(), t->highest(), changed, net);
    CHECK(t->lowest() >= lo - 1e-9 && t->highest() <= hi + 1e-9);
    CHECK(changed > 0.01);
    CHECK(changed < 0.5 * (hi - lo));
    // the same seed: the same ground
    Terrain again = before;
    tf::erode(again, s);
    CHECK(again.z == t->z);
}

TEST(t45d_6_masks)
{
    auto t = tf::plane(0, 0, 60, 60, 1, 10, 0.5, 0);  // 26.6 degrees everywhere
    CHECK(t.has_value());
    if (!t) return;
    tf::MaskSettings s;
    s.slopeMax = 20;
    auto m = tf::mask(*t, s, {});
    CHECK(*std::max_element(m.begin(), m.end()) == 0);
    s.slopeMax = 30;
    m = tf::mask(*t, s, {});
    CHECK(*std::min_element(m.begin(), m.end()) == 1);
    // height: below 10 only (the south half), fading over 2 m
    tf::MaskSettings h;
    h.heightMax = 10, h.falloff = 2;
    m = tf::mask(*t, h, {});
    CHECK(m[t->index(30, 5)] == 1 && m[t->index(30, 50)] == 0);
    // distance from a road along y = 30: none within 5 m, all beyond 5 + 2
    tf::MaskSettings d;
    d.distance = 5, d.falloff = 2;
    ON_Polyline road;
    road.Append(ON_3dPoint(-10, 30, 0)), road.Append(ON_3dPoint(70, 30, 0));
    m = tf::mask(*t, d, {road});
    bool ok = true;
    for (int j = 0; j < t->ny; ++j)
        for (int i = 0; i < t->nx; ++i) {
            const double dist = std::fabs(t->y0 + j * t->dy - 30);
            const double v = m[t->index(i, j)];
            if (dist <= 5 && v != 0) ok = false;
            if (dist >= 7 && v != 1) ok = false;
        }
    CHECK(ok);
    // a closed outline: nothing inside
    ON_Polyline sq;
    sq.Append(ON_3dPoint(10, 10, 0)), sq.Append(ON_3dPoint(20, 10, 0)), sq.Append(ON_3dPoint(20, 20, 0)), sq.Append(ON_3dPoint(10, 20, 0)), sq.Append(ON_3dPoint(10, 10, 0));
    tf::MaskSettings c;
    c.falloff = 1;
    m = tf::mask(*t, c, {sq});
    CHECK(m[t->index(15, 15)] == 0 && m[t->index(40, 40)] == 1);
}

TEST(t45d_7_contours_on_a_plane)
{
    auto t = tf::plane(0, 0, 100, 50, 1, 5, 0.1, 90);  // z = 0.1 x
    CHECK(t.has_value());
    if (!t) return;
    std::vector<double> levels;
    const auto lines = tf::contours(*t, 1, 0, levels);
    CHECK(lines.size() == 11);  // 0 .. 10
    bool ok = true;
    for (size_t i = 0; i < lines.size(); ++i)
        for (int k = 0; k < lines[i].Count(); ++k) {
            const ON_3dPoint p = lines[i][k];
            if (std::fabs(p.z - levels[i]) > 1e-12 || std::fabs(p.x - 10 * levels[i]) > 1e-6) ok = false;
        }
    CHECK(ok);
    // one polyline a level, end to end across the grid
    CHECK(lines[5].Count() == 51);
    // a hill's contours close
    auto h = tf::plane(-30, -30, 60, 60, 1, 0, 0, 0);
    for (int j = 0; j < h->ny; ++j)
        for (int i = 0; i < h->nx; ++i) {
            const ON_3dPoint p = h->point(i, j);
            h->at(i, j) = hill(std::hypot(p.x, p.y));
        }
    const auto rings = tf::contoursAt(*h, 5);
    CHECK(rings.size() == 1 && rings[0].IsClosed(0));
}

TEST(t45d_8_drape)
{
    auto t = tf::plane(0, 0, 100, 100, 1, 10, 0.1, 90);  // z = 10 + 0.1 (x - 50)
    CHECK(t.has_value());
    if (!t) return;
    ON_LineCurve road(ON_3dPoint(0, 50, 0), ON_3dPoint(100, 50, 0));
    const ON_Polyline pl = tf::followGround(*t, road, 0.5, 0, 0);
    bool ok = pl.Count() > 100;
    for (int k = 0; k < pl.Count(); ++k)
        if (std::fabs(pl[k].z - (10 + 0.1 * (pl[k].x - 50))) > 1e-9) ok = false;
    CHECK(ok);
    // smoothing a straight slope keeps it in the middle
    const ON_Polyline sm = tf::followGround(*t, road, 0.5, 0, 10);
    std::printf("    smoothed road: %d points, middle at x %.3f z %.4f\n", sm.Count(), sm[sm.Count() / 2].x, sm[sm.Count() / 2].z);
    CHECK(std::fabs(sm[sm.Count() / 2].z - 10) < 0.01);
    // a footprint: lowest, mean, highest under it
    const tf::Under u = tf::heightsUnder(*t, box2(40, 40, 60, 60));
    CHECK(std::fabs(u.low - 9) < 1e-9 && std::fabs(u.high - 11) < 1e-9 && std::fabs(u.mean - 10) < 0.05);
}

TEST(t45d_9_nodes_in_a_graph)
{
    const char* request = R"({"nodes": [
        {"name": "ground", "kind": "terrain.plane", "set": {"Width": 80, "Length": 60, "Cell": 1, "Height": 10, "Grade": 0.12, "Direction": 0}},
        {"name": "rough", "kind": "terrain.noise", "set": {"Amplitude": 1.5, "Wavelength": 30, "Seed": 2}},
        {"name": "pad", "kind": "curve.rect", "set": {"Plane": "40,30,0", "X Size": 20, "Y Size": 12}},
        {"name": "grade", "kind": "terrain.grade", "set": {"Cut Slope": 1.5, "Fill Slope": 2}},
        {"name": "lines", "kind": "terrain.contours", "set": {"Interval": 1, "Major Every": 5}},
        {"name": "ok", "kind": "terrain.mask", "set": {"Slope Max": 20, "Distance": 2, "Falloff": 2}},
        {"name": "trees", "kind": "scatter.surface", "set": {"Count": 0, "Spacing": 4, "Density": "mask", "Seed": 1}},
        {"name": "box", "kind": "sf.center_box", "set": {"Base": "40,30,0", "X": 5, "Y": 4, "Z": 3}},
        {"name": "sit", "kind": "terrain.drape", "set": {"Mode": "auto"}}
      ],
      "links": ["ground.Terrain -> rough.Terrain", "rough.Terrain -> grade.Terrain", "pad.Rectangle -> grade.Pads",
                "grade.Terrain -> lines.Terrain", "grade.Terrain -> ok.Terrain", "grade.Pads -> ok.Avoid",
                "ok.Terrain -> trees.Geometry", "grade.Terrain -> sit.Terrain", "box.Box -> sit.Geometry"]})";
    Run r(request);
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.why.c_str()), void();
    for (const char* n : {"ground", "rough", "pad", "grade", "lines", "ok", "trees", "box", "sit"})
        if (!r.error(n).empty()) std::printf("    %s: %s\n", n, r.error(n).c_str());
    CHECK(r.error("grade").empty() && r.error("lines").empty() && r.error("ok").empty() && r.error("trees").empty() && r.error("sit").empty());
    const Data& terr = r.out("grade", "Terrain");
    CHECK(terr.size() == 1);
    if (terr.empty()) return;
    const auto* g = terr[0].asGeometry();
    CHECK(g && *g && dn::isTerrain(**g));
    const at::AttrPtr a = at::attributesOf(*g);
    CHECK(a && a->find("height") && a->find("slope") && a->find("aspect") && a->find("cutfill"));
    const Data& cut = r.out("grade", "Cut");
    const Data& fill = r.out("grade", "Fill");
    const Data& lv = r.out("grade", "Levels");
    CHECK(cut.size() == 1 && fill.size() == 1 && lv.size() == 1);
    if (cut.size() == 1 && fill.size() == 1) {
        std::printf("    graph: level %.2f, cut %.1f, fill %.1f m3, %zu minor and %zu major contours, %zu slope edges\n", lv.empty() ? 0 : *lv[0].asNumber(),
                    *cut[0].asNumber(), *fill[0].asNumber(), r.out("lines", "Minor").size(), r.out("lines", "Major").size(), r.out("grade", "Slope Edges").size());
        CHECK(std::fabs(*cut[0].asNumber() - *fill[0].asNumber()) < 0.01 * *cut[0].asNumber());
    }
    CHECK(r.out("lines", "Minor").size() > 5 && !r.out("lines", "Major").empty());
    CHECK(!r.out("grade", "Slope Edges").empty());
    const at::AttrPtr ma = at::attributesOf(*r.out("ok", "Terrain")[0].asGeometry());
    CHECK(ma && ma->find("mask") && ma->find("cutfill"));
    // trees: none on the pad, none steeper than ~22 degrees
    const Data& tr = r.out("trees", "Points");
    CHECK(tr.size() == 1);
    if (tr.size() == 1) {
        const auto* pc = ON_PointCloud::Cast(tr[0].asGeometry()->get());
        CHECK(pc && pc->m_P.Count() > 20);
        bool onPad = false;
        for (int i = 0; pc && i < pc->m_P.Count(); ++i)
            if (std::fabs(pc->m_P[i].x - 40) < 10 && std::fabs(pc->m_P[i].y - 30) < 6) onPad = true;
        CHECK(!onPad);
        std::printf("    %d trees\n", pc ? pc->m_P.Count() : 0);
    }
    // the box sits on the pad's level
    const Data& sat = r.out("sit", "Geometry");
    CHECK(sat.size() == 1);
    if (sat.size() == 1 && !lv.empty()) {
        const ON_BoundingBox bb = sat[0].asGeometry()->get()->BoundingBox();
        CHECK(std::fabs(bb.m_min.z - *lv[0].asNumber()) < 1e-3);
    }
    // a plain mesh is refused with a hint
    Run bad(R"({"nodes": [{"name": "m", "kind": "mesh.plane"}, {"name": "n", "kind": "terrain.noise"}], "links": ["m.Mesh -> n.Terrain"]})");
    CHECK(bad.ok && bad.error("n").find("Terrain from Mesh") != std::string::npos);
}

TEST(t45d_10_speed_500_grid)
{
    // contours of a hill over 500 x 500 m at 1 m: a 501 x 501 grid
    std::vector<std::unique_ptr<ON_Curve>> curves;
    std::vector<const ON_Curve*> cs;
    for (int lv = 1; lv <= 39; ++lv) {
        const double r = 120 * std::sqrt(std::log(40.0 / lv));
        ON_Circle c(ON_Plane(ON_3dPoint(0, 0, lv), ON_3dVector::ZAxis), r);
        auto nc = std::make_unique<ON_NurbsCurve>();
        c.GetNurbForm(*nc);
        cs.push_back(nc.get());
        curves.push_back(std::move(nc));
    }
    ON_Polyline frame;  // the site's corners at the ground
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{-250, -250}, {250, -250}, {250, 250}, {-250, 250}, {-250, -250}}) frame.Append(ON_3dPoint(x, y, 0));
    ON_PolylineCurve fc(frame);
    cs.push_back(&fc);
    tf::FitSettings s;
    s.cell = 1;
    auto t0 = std::chrono::steady_clock::now();
    auto t = tf::fromContours(cs, s);
    const double fit = secondsSince(t0);
    CHECK(t.has_value());
    if (!t) return;
    CHECK(t->nx == 501 && t->ny == 501);
    double worst = 0;
    for (int lv = 5; lv <= 35; lv += 10) {
        const double r = 120 * std::sqrt(std::log(40.0 / lv));
        for (int k = 0; k < 100; ++k) worst = std::max(worst, std::fabs(t->heightAt(r * std::cos(k * 0.0628), r * std::sin(k * 0.0628)) - lv));
    }
    t0 = std::chrono::steady_clock::now();
    tf::addNoise(*t, 1, 40, 4, 3);
    const double noise = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    tf::smooth(*t, 2);
    const double smo = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    tf::Pad pad;
    pad.outline = box2(20, 20, 80, 60);
    pad.balance = true;
    const auto res = tf::grade(*t, {pad}, {});
    const double grd = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    tf::ErodeSettings es;
    es.droplets = 50000;
    tf::erode(*t, es);
    const double ero = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    std::vector<double> levels;
    const auto lines = tf::contours(*t, 1, 0, levels);
    const double con = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    ON_Polyline road;
    road.Append(ON_3dPoint(-250, -100, 0)), road.Append(ON_3dPoint(0, 0, 0)), road.Append(ON_3dPoint(250, 80, 0));
    tf::MaskSettings ms;
    ms.slopeMax = 15, ms.distance = 4;
    const auto m = tf::mask(*t, ms, {road});
    const double msk = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    const ON_Mesh mesh = dn::terrainMesh(*t);
    const double msh = secondsSince(t0);
    std::printf("    501 x 501: fit %.2f s (worst on the contours %.3f m), noise %.3f, smooth %.3f, grade %.3f (cut %.0f fill %.0f), erode 50k %.3f, "
                "contours %.3f (%zu lines), mask %.3f, mesh %.3f s\n",
                fit, worst, noise, smo, grd, res[0].cut, res[0].fill, ero, con, lines.size(), msk, msh);
    CHECK(worst < 0.15);
    CHECK(fit < testing::loadScaled(20));
    CHECK(noise + smo + grd + con + msk + msh < testing::loadScaled(10));
    CHECK(m.size() == t->z.size());
}

TEST(t45d_11_diagram_contour_roles)
{
    // Contour lines in plan, one passing under a 10 m box: drawn as the style's contour lines (minor thinner than major),
    // the one under the box broken where the box stands; the diagram's checks pass.
    dn::DiagramRequest rq;
    rq.view.kind = dn::DiagramViewKind::Plan;
    dn::DiagramStep st;
    st.title = "GRADE  平整";
    ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0),  ON_3dPoint(10, 0, 0),  ON_3dPoint(10, 10, 0),  ON_3dPoint(0, 10, 0),
                             ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    dn::DiagramObject box;
    box.geometry = std::shared_ptr<const ON_Geometry>(ON_BrepBox(corners));
    st.objects.push_back(box);
    ON_Polyline under, clear;
    for (int k = 0; k <= 60; ++k) under.Append(ON_3dPoint(-25 + k, 5, 0)), clear.Append(ON_3dPoint(-25 + k, -8, 0));
    dn::DiagramObject minor;
    minor.geometry = std::make_shared<ON_PolylineCurve>(under);
    minor.role = "contour";
    st.objects.push_back(minor);
    dn::DiagramObject major;
    major.geometry = std::make_shared<ON_PolylineCurve>(clear);
    major.role = "contour_major";
    st.objects.push_back(major);
    rq.steps.push_back(st);
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 1);
    if (sh.tiles.empty()) return;
    int minors = 0, majors = 0;
    double wMinor = 0, wMajor = 0;
    for (const auto& it : sh.tiles[0].items) {
        if (it.role == "contour") ++minors, wMinor = it.width;
        if (it.role == "contour_major") ++majors, wMajor = it.width;
    }
    std::printf("    plan: %d minor contour pieces, %d major, widths %.2f / %.2f\n", minors, majors, wMinor, wMajor);
    CHECK(minors == 2);  // broken under the box
    CHECK(majors == 1);  // clear of it
    CHECK(wMajor > wMinor);
    const auto roles = dn::diagramRoleNames();
    CHECK(std::find(roles.begin(), roles.end(), "contour") != roles.end());
    const dn::DiagramCheck ck = dn::checkDiagram(sh, &rq);
    for (const auto& p : ck.problems) std::printf("    check: %s\n", p.c_str());
    CHECK(ck.problems.empty());
}
