// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52B (docs/commands/structure.md section 4): how far a form is from the compression-only (or, for a saddle, the
// tension) form on the same supports. A catenary vault and a shallow cap follow it (small); a hemisphere bends near its
// foot (medium); a box-like roof works in bending (large: regular structure + skin first); a saddle is compared with a
// tension net; millimetre and metre models alike; the blend at 0, 50 and 100 %; the time at the default density; the
// command, its layers and user strings; the node.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/StructureFunicular.h"
#include "core/VoxelField.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#include "timing.h"

namespace dn::nodes::kindlib {
const std::vector<std::string>& structureWords();
}

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A spherical surface of radius R from its top down to polar angle `downDeg` from the top, its rim on z = 0
// (90: a hemisphere).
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

// A vault whose section across y is a catenary (span 2·half, rise from its parameter a), `len` long along x, as a
// fine mesh; its long edges on z = 0.
std::shared_ptr<const ON_Geometry> catenaryVault(double half, double a, double len, double scale = 1)
{
    auto m = std::make_shared<ON_Mesh>();
    const int nx = 40, ny = 60;
    const double top = a * std::cosh(half / a);
    for (int i = 0; i <= nx; ++i)
        for (int j = 0; j <= ny; ++j) {
            const double y = -half + 2 * half * j / ny;
            m->SetVertex(m->m_V.Count(), ON_3dPoint(len * i / nx * scale, y * scale, (top - a * std::cosh(y / a)) * scale));
        }
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const int v = i * (ny + 1) + j;
            m->SetQuad(m->m_F.Count(), v, v + ny + 1, v + ny + 2, v + 1);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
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

st::FunicularResult run(std::vector<std::shared_ptr<const ON_Geometry>> forms, double mpu = 1, st::FunicularMode mode = st::FunicularMode::Auto,
                        double blend = 0, int nodes = st::kFunicularNodesDefault)
{
    st::FunicularRequest rq;
    rq.forms = std::move(forms);
    rq.metersPerUnit = mpu;
    rq.mode = mode;
    rq.blend = blend;
    rq.nodes = nodes;
    return st::funicular(rq);
}

void show(const char* what, const st::FunicularResult& r)
{
    std::printf("  %s: %s %s, %d nodes %d held, %d rounds %d steps %.0f ms; rise %.2f max %.1f%% p90 %.1f%% mean %.1f%% index %.2f, %zu zones, top:",
                what, r.tension ? "tension" : "compression", st::deviationLevelKey(r.level), r.nodes, r.heldNodes, r.rounds, r.solverSteps, r.ms,
                r.rise, r.maxShare * 100, r.p90Share * 100, r.meanShare * 100, r.index, r.zones.size());
    for (size_t i : r.read.shown) std::printf(" %s %.0f", r.read.ranked[i].system->id.c_str(), r.read.ranked[i].score);
    std::printf("\n    shares +%.2f -%.2f s %.2f f %.2f; %s", r.read.f.share[0], r.read.f.share[1], r.read.f.share[2], r.read.f.share[3], r.modeNote.c_str());
    for (const auto& n : r.notes) std::printf(" | %s", n.c_str());
    std::printf("\n");
}

}  // namespace

TEST(funicular_catenary_vault_is_small)
{
    const auto r = run({catenaryVault(10, 6, 24)});
    show("catenary vault", r);
    CHECK(r.ok);
    CHECK(!r.tension);
    CHECK(r.level == st::DeviationLevel::Small);
    CHECK(r.maxShare < 0.05);
    CHECK(r.zones.empty());
}

TEST(funicular_shallow_cap_is_small)
{
    const auto r = run({cap(30, 30)});
    show("shallow cap", r);
    CHECK(r.ok);
    CHECK(r.level == st::DeviationLevel::Small);
}

TEST(funicular_hemisphere)
{
    const auto r = run({cap(15, 90)});
    show("hemisphere", r);
    CHECK(r.ok);
    CHECK(!r.tension);
    CHECK(r.level != st::DeviationLevel::Large);
}

TEST(funicular_box_roof_is_large)
{
    const auto r = run({box(40, 40, 6)});
    show("box", r);
    CHECK(r.ok);
    CHECK(r.level == st::DeviationLevel::Large);
    CHECK(!r.read.shown.empty() && r.read.ranked[r.read.shown[0]].system->id == "regular_skin");
}

TEST(funicular_saddle_uses_tension)
{
    const auto r = run({saddle(14, 8)});
    show("saddle", r);
    CHECK(r.ok);
    CHECK(r.tension);
    CHECK(r.level == st::DeviationLevel::Small);
    const auto c = run({saddle(14, 8)}, 1, st::FunicularMode::Compression);
    show("saddle in compression", c);
    CHECK(c.ok && !c.tension);
}

TEST(funicular_steep_saddle_uses_tension)
{
    const auto r = run({saddle(10, 8)});
    show("steep saddle", r);
    CHECK(r.ok && r.tension);
    CHECK(r.level == st::DeviationLevel::Small);
    CHECK(funicularReport(r, false).find("tension net") != std::string::npos);
    CHECK(funicularReport(r, true).find("受拉") != std::string::npos);
}

TEST(funicular_mm_and_m_alike)
{
    const auto m = run({cap(15, 90)}, 1);
    const auto mm = run({cap(15, 90, 1000)}, 0.001);
    show("hemisphere m", m);
    show("hemisphere mm", mm);
    CHECK(m.ok && mm.ok);
    CHECK(std::fabs(m.maxShare - mm.maxShare) < 0.01);
    CHECK(std::fabs(m.p90Share - mm.p90Share) < 0.01);
    CHECK(m.level == mm.level);
    // Card 52F: within half a percent. The rise is the even net's highest node; the net had a node pinned at the very top
    // only because the closed mesh was folded there (a "crease" the evening kept), so both were exactly 15 m. Now the top
    // node lands a little off the pole, slightly differently at each scale (14.980 and 14.982 m).
    CHECK(std::fabs(mm.rise / 1000 - m.rise) < 5e-3 * m.rise);
    CHECK(std::abs(m.nodes - mm.nodes) <= m.nodes / 20);
    const auto v = run({catenaryVault(10, 6, 24, 1000)}, 0.001);
    CHECK(v.ok && v.level == st::DeviationLevel::Small);
    // The report says metres either way.
    CHECK(st::funicularReport(mm, false).find("Rise 15 m") != std::string::npos);
}

TEST(funicular_blend_0_50_100)
{
    const auto r = run({cap(15, 90)}, 1, st::FunicularMode::Auto, 0.5);
    CHECK(r.ok);
    CHECK(r.blended.m_V.Count() == r.design.m_V.Count());
    const ON_Mesh b0 = st::blendToward(r.design, r.found, 0), b100 = st::blendToward(r.design, r.found, 1);
    double d0 = 0, d100 = 0, d50 = 0, gap = 0;
    for (int i = 0; i < r.design.m_V.Count(); ++i) {
        const ON_3dPoint a = r.design.Vertex(i), f = r.found.Vertex(i);
        d0 = std::max(d0, b0.Vertex(i).DistanceTo(a));
        d100 = std::max(d100, b100.Vertex(i).DistanceTo(f));
        d50 = std::max(d50, r.blended.Vertex(i).DistanceTo(ON_3dPoint((a + f) / 2)));
        gap = std::max(gap, a.DistanceTo(f));
    }
    CHECK(d0 < 1e-6 && d100 < 1e-6 && d50 < 1e-6);
    CHECK(gap > 0.5);  // the hemisphere does differ from its compression form
    // The blend lies between them: the deviation of the 50 % blend from the same compression form is about half.
    const auto half = run({std::make_shared<ON_Mesh>(r.blended)}, 1);
    show("hemisphere blended 50%", half);
    CHECK(half.ok && half.maxShare < r.maxShare * 0.75);
    CHECK(st::funicularReport(r, false).find("Blended 50%") != std::string::npos);
}

TEST(funicular_time_in_budget)
{
    // A few seconds at the default density at most (checked loosely: other builds may load the machine).
    st::FunicularRequest rq;
    rq.forms = {box(40, 40, 6), cap(15, 90)};
    rq.metersPerUnit = 1;
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = st::funicular(rq);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  two forms, %d nodes: %.2f s (%.0f ms inside)\n", r.nodes, s, r.ms);
    CHECK(r.ok);
    CHECK(r.nodes >= 700 && r.nodes <= 1600);
    CHECK(s < testing::loadScaled(3.0));
    // Denser: about as asked, still a few seconds.
    rq.forms = {cap(15, 90)};
    rq.nodes = 4000;
    const auto d = st::funicular(rq);
    std::printf("  4000 asked: %d nodes, %.0f ms\n", d.nodes, d.ms);
    CHECK(d.ok && d.nodes > 3000 && d.ms < testing::loadScaled(8000));
}

TEST(funicular_zones_and_marks)
{
    const auto r = run({box(40, 40, 6)});
    CHECK(r.ok && !r.zones.empty());
    CHECK(r.marks.size() == 3);
    for (const auto& z : r.zones) CHECK(!z.outline.empty() && z.peak >= st::kDeviationZone);
    // Bands: every triangle's area lands in some band; the deepest band is used on a box.
    double bands = 0;
    for (const auto& b : r.bands) bands += b.area;
    double area = 0;
    for (int i = 0; i < r.design.m_F.Count(); ++i) {
        const ON_MeshFace& f = r.design.m_F[i];
        area += ON_CrossProduct(r.design.Vertex(f.vi[1]) - r.design.Vertex(f.vi[0]), r.design.Vertex(f.vi[2]) - r.design.Vertex(f.vi[0])).Length() / 2;
    }
    CHECK(std::fabs(bands - area) < 0.02 * area);
    CHECK(r.bands.back().mesh.m_F.Count() > 0);
    const auto j = json::write(st::funicularJson(r));
    CHECK(j.find("\"reading\":\"large\"") != std::string::npos || j.find("\"reading\": \"large\"") != std::string::npos);
}

TEST(funicular_needs_supports)
{
    ON_Sphere s(ON_3dPoint(0, 0, 20), 8);
    st::FunicularRequest rq;
    rq.forms = {std::shared_ptr<const ON_Geometry>(ON_BrepSphere(s))};
    rq.groundZ = 0;
    rq.metersPerUnit = 1;
    const auto r = st::funicular(rq);
    CHECK(!r.ok && r.needSupports);
    rq.supports = {ON_3dPoint(-6, -6, 14), ON_3dPoint(6, -6, 14), ON_3dPoint(6, 6, 14), ON_3dPoint(-6, 6, 14)};
    const auto g = st::funicular(rq);
    show("sphere on 4 points", g);
    CHECK(g.ok && g.heldNodes >= 4);
}

TEST(funicular_command_layers_and_strings)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*box(40, 40, 6));
    doc.setSelection({id});
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    runner.typed("StructureFunicular");
    runner.typed("Density=600");
    runner.typed("Blend=30");
    runner.input(Input::enter());
    CHECK(!runner.active());
    CHECK(all.find("nodes") != std::string::npos && all.find("ms") != std::string::npos);
    CHECK(all.find("Reading: large") != std::string::npos);
    CHECK(all.find("Concept only") != std::string::npos);
    auto count = [&](const char* part) {
        int n = 0;
        for (const Object& o : doc.objects())
            if (o.layer >= 0 && doc.layers()[size_t(o.layer)].name.find(part) != std::string::npos) ++n;
        return n;
    };
    const int bands = count("Deviation");
    CHECK(bands >= 3 && count("Funicular") == 1 && count("Zones") >= 1 && count("Marks") == 3 && count("Blend") == 1);
    bool strings = false;
    for (const Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == "struct.funicular.reading" && v == "large") strings = true;
    CHECK(strings);
    // The form itself is untouched.
    CHECK(doc.find(id) != nullptr && ON_Brep::Cast(doc.find(id)->geometry.get()) != nullptr);
    // Again: the last run's objects replaced (the blend kept until the next blend).
    runner.typed("StructureFunicular");
    doc.setSelection({id});
    runner.input(Input::enter());
    runner.typed("Blend=0");
    runner.input(Input::enter());
    CHECK(count("Deviation") == bands && count("Funicular") == 1);
    // StructureSuggest Deviation=Yes ranks regular + skin first for the box.
    all.clear();
    doc.setSelection({id});
    runner.typed("StructureSuggest");
    runner.typed("Deviation=Yes");
    runner.typed("Regions=No");
    runner.input(Input::enter());
    CHECK(all.find("1. Regular structure") != std::string::npos || all.find("(regular_skin") != std::string::npos);
    CHECK(all.find("Deviation from the compression-only form: large") != std::string::npos);
    const size_t first = all.find("\n1. ");
    CHECK(first != std::string::npos && all.find("regular_skin", first) < all.find("\n2. ", first));
}

TEST(funicular_node)
{
    using namespace dn::nodes;
    const auto& w = kindlib::structureWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    const NodeKind* k = nullptr;
    for (const NodeKind& n : nodeKinds())
        if (n.key == "struct.funicular") k = &n;
    CHECK(k != nullptr);
    if (!k) return;
    bool ok = has(k->name) && has(k->category) && !kindDescription(k->key).empty();
    for (const Port& p : k->inputs) ok = ok && has(p.name);
    for (const Port& p : k->outputs) ok = ok && has(p.name);
    CHECK(ok);
}

TEST(funicular_map_above_the_form)
{
    // The map lies on the side the form is seen from (above, for an open roof), a hair off it everywhere.
    for (const auto& form : {saddle(14, 8), cap(15, 90)}) {
        const auto r = run({form});
        CHECK(r.ok);
        int below = 0, n = 0;
        const TriangleTree tree(trianglesOfMeshes({&r.design}));
        for (const auto& b : r.bands)
            for (int i = 0; i < b.mesh.m_V.Count(); ++i) {
                const ON_3dPoint p = b.mesh.Vertex(i);
                const auto q = tree.nearest(p);
                ++n;
                if (p.z < q.point.z - 1e-9) ++below;
            }
        std::printf("  map points below the form: %d of %d\n", below, n);
        CHECK(below < n / 50);
    }
}
