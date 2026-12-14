// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BooleanSplit (docs/commands/boolean_split.md).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(const ON_Plane& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(base, r)), h * base.zaxis, true, kTol, why);
}
std::unique_ptr<ON_Brep> sphere(double r, const ON_3dPoint& c)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * ON_PI, kTol, why);
}
// A flat rectangle at height z, from (x0, y0) to (x1, y1).
std::unique_ptr<ON_Brep> sheet(double x0, double y0, double x1, double y1, double z)
{
    ON_PlaneSurface ps(ON_Plane(P(0, 0, z), ON_3dVector(0, 0, 1)));
    ps.SetExtents(0, ON_Interval(x0, x1), true);
    ps.SetExtents(1, ON_Interval(y0, y1), true);
    auto b = std::make_unique<ON_Brep>();
    b->NewFace(ps);
    return b;
}
// A wavy sheet z = z0 + a sin(x / 4) over the rectangle.
std::unique_ptr<ON_Brep> wavy(double x0, double y0, double x1, double y1, double z0, double a)
{
    const int n = 12;
    ON_NurbsSurface s(3, false, 4, 4, n, 4);
    for (int i = 0; i < n + 2; ++i) s.SetKnot(0, i, std::clamp(i - 2, 0, n - 3) / double(n - 3));
    for (int i = 0; i < 6; ++i) s.SetKnot(1, i, i < 3 ? 0 : 1);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < 4; ++j) {
            const double x = x0 + (x1 - x0) * i / (n - 1), y = y0 + (y1 - y0) * j / 3;
            s.SetCV(i, j, P(x, y, z0 + a * std::sin(x / 4)));
        }
    auto b = std::make_unique<ON_Brep>();
    b->NewFace(s);
    return b;
}

double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.002;
    s.maxAngle = 5;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}

// `count` valid closed pieces, each facing out, adding up to `total`.
bool pieces(const dn::BooleanResult& r, size_t count, double total, const char* name, std::vector<double>* each = nullptr)
{
    bool ok = r.error.empty() && r.breps.size() == count;
    double v = 0;
    for (const auto& b : r.breps) {
        ON_wString s;
        ON_TextLog log(s);
        const bool good = b->IsValid(&log) && b->IsSolid();
        if (!good) std::fprintf(stderr, "%ls\n", static_cast<const wchar_t*>(s));
        const double bv = volume(*b);
        ok = ok && good && bv > 0;
        v += bv;
        if (each) each->push_back(bv);
    }
    ok = ok && std::abs(v - total) <= 0.002 * total;
    if (!ok) std::fprintf(stderr, "  %s: error '%s', %zu pieces, volume %.4f (expected %.4f)\n", name, r.error.c_str(), r.breps.size(), v, total);
    return ok;
}
}  // namespace

TEST(boolean_split_1_box_by_sphere)
{
    auto b = box(0, 0, 0, 10, 10, 10), s = sphere(4, P(10, 10, 10));
    const auto r = dn::booleanSplit(*b, *s, kTol);
    std::vector<double> v;
    CHECK(pieces(r, 2, 1000, "box by sphere", &v));
    // The corner inside the sphere is an eighth of the ball.
    const double eighth = 4.0 / 3 * ON_PI * 64 / 8;
    CHECK(v.size() == 2 && std::abs(std::min(v[0], v[1]) - eighth) < 0.01 * eighth);
}

TEST(boolean_split_2_box_by_plane)
{
    auto b = box(0, 0, 0, 10, 10, 10), p = sheet(-5, -5, 15, 15, 4);
    const auto r = dn::booleanSplit(*b, *p, kTol);
    std::vector<double> v;
    CHECK(pieces(r, 2, 1000, "box by plane", &v));
    std::sort(v.begin(), v.end());
    CHECK(v.size() == 2 && std::abs(v[0] - 400) < 0.5 && std::abs(v[1] - 600) < 0.5);
    // Each piece's faces are planes; one of them lies at z = 4.
    for (const auto& piece : r.breps) {
        bool cap = false;
        for (int i = 0; i < piece->m_F.Count(); ++i) {
            const ON_BoundingBox bb = piece->m_F[i].BoundingBox();
            cap = cap || (std::abs(bb.m_min.z - 4) < 1e-6 && std::abs(bb.m_max.z - 4) < 1e-6);
        }
        CHECK(cap);
    }
}

TEST(boolean_split_3_cylinder_by_wavy_sheet)
{
    auto c = cylinder(ON_Plane(P(10, 5, 0), ON_3dVector(0, 0, 1)), 4, 10);
    auto w = wavy(0, -5, 20, 15, 5, 2);
    const auto r = dn::booleanSplit(*c, *w, kTol);
    CHECK(pieces(r, 2, ON_PI * 16 * 10, "cylinder by wavy sheet"));
    // The cut faces lie on the sheet.
    const ON_Surface* ws = w->m_S[0];
    for (const auto& piece : r.breps)
        for (int i = 0; i < piece->m_F.Count(); ++i) {
            const ON_BrepFace& f = piece->m_F[i];
            const ON_Interval du = f.Domain(0), dv = f.Domain(1);
            const ON_3dPoint m = f.PointAt(du.Mid(), dv.Mid());
            if (m.z < 1 || m.z > 9) continue;  // the ends
            const ON_3dPoint q = f.PointAt(du.ParameterAt(0.3), dv.ParameterAt(0.6));
            double u = 0, v = 0;
            const double dSide = std::abs(std::hypot(q.x - 10, q.y - 5) - 4);
            if (dSide < 1e-4) continue;  // the side
            CHECK(dn::nearestOnSurface(*ws, q, u, v) < 0.01);
        }
}

TEST(boolean_split_4_5_not_through_and_apart)
{
    auto b = box(0, 0, 0, 10, 10, 10);
    auto half = sheet(-5, -5, 5, 15, 4);  // ends inside the box
    const auto r = dn::booleanSplit(*b, *half, kTol);
    CHECK(r.error == "The cutter does not divide it completely." && r.breps.empty() && r.meet);
    auto far = sheet(20, 20, 30, 30, 4);
    const auto r2 = dn::booleanSplit(*b, *far, kTol);
    CHECK(!r2.error.empty() && r2.breps.empty() && !r2.meet);
}

TEST(boolean_split_6_bar_through_a_block)
{
    // The block cuts a middle piece out of the bar; the two ends left are separate pieces.
    auto bar = box(-10, -1, -1, 10, 1, 1), block = box(-1, -3, -3, 1, 3, 3);
    const auto r = dn::booleanSplit(*bar, *block, kTol);
    std::vector<double> v;
    CHECK(pieces(r, 3, 80, "bar through block", &v));
    std::sort(v.begin(), v.end());
    CHECK(v.size() == 3 && std::abs(v[0] - 8) < 0.01 && std::abs(v[2] - 36) < 0.01);
}

TEST(boolean_split_7_two_planes_by_command_and_8_two_boxes)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    auto a = box(0, 0, 0, 10, 10, 10), b = box(20, 0, 0, 30, 10, 10);
    auto p1 = sheet(-5, -5, 35, 15, 3), p2 = sheet(-5, -5, 35, 15, 7);
    const auto ia = doc.add(*a), ib = doc.add(*b), i1 = doc.add(*p1), i2 = doc.add(*p2);
    const int layer = doc.find(ia)->layer;
    doc.setSelection({ia, ib});
    run.typed("BooleanSplit");
    CHECK(run.active() && doc.selected().empty());
    doc.setSelection({i1, i2});
    run.typed("");
    CHECK(!run.active());
    CHECK(said == "2 solids split into 6 pieces.");
    CHECK(!doc.find(ia) && !doc.find(ib) && doc.find(i1) && doc.find(i2));
    CHECK(doc.selected().size() == 6);
    double total = 0;
    for (auto id : doc.selected()) {
        const auto* o = doc.find(id);
        const auto* pb = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        CHECK(pb && pb->IsSolid() && o->layer == layer);
        if (pb) total += volume(*pb);
    }
    CHECK(std::abs(total - 2000) < 1);
    // One undo brings the boxes back.
    run.typed("Undo");
    CHECK(doc.find(ia) && doc.find(ib) && doc.objects().size() == 4);
}

TEST(boolean_split_9_open_surface_and_misses)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    // The reason, not the "...: cancelled" line after it (batch 27C: a Boolean that changes nothing ends cancelled).
    run.onMessage([&](const std::string& m) {
        if (m.find(": cancelled") == std::string::npos) said = m;
    });
    auto s = sheet(0, 0, 10, 10, 0), cutter = box(2, 2, -5, 4, 4, 5);
    const auto is = doc.add(*s), ic = doc.add(*cutter);
    doc.setSelection({is});
    run.typed("BooleanSplit");
    doc.setSelection({ic});
    run.typed("");
    CHECK(!run.active() && said.find("use Split") != std::string::npos && doc.find(is) && doc.objects().size() == 2);
    // A sheet that stops inside the box: nothing changes, and it says why.
    auto b = box(20, 0, 0, 30, 10, 10), half = sheet(15, -5, 25, 15, 5);
    const auto ib = doc.add(*b), ih = doc.add(*half);
    doc.setSelection({ib});
    run.typed("BooleanSplit");
    doc.setSelection({ih});
    run.typed("");
    CHECK(said.find("does not divide") != std::string::npos && doc.find(ib));
}

TEST(boolean_split_11_filleted_box_by_plane)
{
    auto b = box(0, 0, 0, 10, 10, 10);
    // Round the four vertical edges.
    std::vector<int> vertical;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_BrepEdge& e = b->m_E[i];
        if (std::abs(e.PointAtStart().z - e.PointAtEnd().z) > 5) vertical.push_back(i);
    }
    const dn::FilletResult f = dn::filletEdges(*b, vertical, 2, kTol);
    CHECK(f.brep != nullptr && f.failed.empty());
    if (!f.brep) return;
    const double whole = volume(*f.brep);
    const auto r = dn::booleanSplit(*f.brep, *sheet(-5, -5, 15, 15, 6), kTol);
    std::vector<double> v;
    CHECK(pieces(r, 2, whole, "filleted box by plane", &v));
    std::sort(v.begin(), v.end());
    CHECK(v.size() == 2 && std::abs(v[0] / whole - 0.4) < 0.002);
    // And by a slanted cylinder through it.
    auto c = cylinder(ON_Plane(P(5, 5, -5), ON_3dVector(0.2, 0.1, 1)), 2, 20);
    const auto r2 = dn::booleanSplit(*f.brep, *c, kTol);
    CHECK(pieces(r2, 2, whole, "filleted box by cylinder"));
}

TEST(boolean_split_12_file)
{
    // Pieces of several splits, each case moved apart along x; written and read back.
    std::vector<dn::BooleanResult> made;
    made.push_back(dn::booleanSplit(*box(0, 0, 0, 10, 10, 10), *sphere(4, P(10, 10, 10)), kTol));
    made.push_back(dn::booleanSplit(*box(0, 0, 0, 10, 10, 10), *sheet(-5, -5, 15, 15, 4), kTol));
    made.push_back(dn::booleanSplit(*cylinder(ON_Plane(P(10, 5, 0), ON_3dVector(0, 0, 1)), 4, 10), *wavy(0, -5, 20, 15, 5, 2), kTol));
    made.push_back(dn::booleanSplit(*box(-10, -1, -1, 10, 1, 1), *box(-1, -3, -3, 1, 3, 3), kTol));
    dn::Document doc;
    std::vector<double> expect;
    for (size_t i = 0; i < made.size(); ++i) {
        CHECK(made[i].error.empty() && made[i].breps.size() >= 2);
        for (const auto& b : made[i].breps) {
            ON_Brep c(*b);
            c.Translate(ON_3dVector(30.0 * double(i), 0, 0));
            doc.add(c);
            expect.push_back(volume(c));
        }
    }
    const char* keep = std::getenv("DNURBS_BOOLEAN_SPLIT_3DM");
    const std::string path = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_boolean_split.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == expect.size());
    for (size_t i = 0; i < back.objects().size() && i < expect.size(); ++i) {
        const auto* b = ON_Brep::Cast(back.objects()[i].geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid() && std::abs(volume(*b) - expect[i]) <= 0.002 * expect[i]);
    }
    if (!keep) std::filesystem::remove(path);
}
