// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39C1 (docs/commands/batch39_plan.md, section 39C): fillet / blend and Boolean weak spots, each measured.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>

#include "core/Boolean.h"
#include "core/FilletEdge.h"
#include "core/HardSurface.h"
#include "core/Measure.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, tol, why);
}

std::unique_ptr<ON_Brep> minus(const ON_Brep& a, const ON_Brep& b)
{
    dn::BooleanResult r = dn::booleanSolids(a, b, dn::BooleanOp::Difference, tol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

std::unique_ptr<ON_Brep> plus(const ON_Brep& a, const ON_Brep& b)
{
    dn::BooleanResult r = dn::booleanSolids(a, b, dn::BooleanOp::Union, tol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

// Edges whose middle lies at height z, inside the rectangle (x0, y0)-(x1, y1) on its outline (within 1e-6).
std::vector<int> ringAt(const ON_Brep& b, double z, double x0, double y0, double x1, double y1)
{
    std::vector<int> out;
    for (int e = 0; e < b.m_E.Count(); ++e) {
        const ON_3dPoint m = b.m_E[e].PointAt(b.m_E[e].Domain().Mid());
        const ON_3dPoint s = b.m_E[e].PointAtStart(), t = b.m_E[e].PointAtEnd();
        if (std::abs(m.z - z) > 1e-6 || std::abs(s.z - z) > 1e-6 || std::abs(t.z - z) > 1e-6) continue;
        const bool onX = std::abs(m.x - x0) < 1e-6 || std::abs(m.x - x1) < 1e-6;
        const bool onY = std::abs(m.y - y0) < 1e-6 || std::abs(m.y - y1) < 1e-6;
        if ((onX && m.y > y0 - 1e-6 && m.y < y1 + 1e-6) || (onY && m.x > x0 - 1e-6 && m.x < x1 + 1e-6)) out.push_back(e);
    }
    return out;
}

int edgeAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-6) return e;
    return -1;
}

double ms(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// Normal curvature of `s` at `p` (normal `n`) along `d`, one-sided (points p + h d, p + 2 h d pulled onto it).
double curvatureAlong(const ON_Surface& s, const ON_3dPoint& p, const ON_3dVector& d, const ON_3dVector& n, double h)
{
    double u = 0, v = 0;
    ON_3dPoint q[3] = {p, p + h * d, p + 2 * h * d};
    for (auto& x : q) {
        dn::nearestOnSurface(s, x, u, v);
        x = s.PointAt(u, v);
    }
    return ((q[2] - 2 * q[1] + q[0]) * n) / (h * h);
}

// The largest difference of the curvature across the seams between the face nearest `toward` (a corner patch) and
// its neighbours, at the seams' quarter points (away from their ends), times `scale`.
double patchSeamCurvatureJump(const ON_Brep& b, const ON_3dPoint& toward, double scale)
{
    int patch = -1;
    double best = 1e300;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        if (b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) continue;
        const double d = b.m_F[f].BoundingBox().Center().DistanceTo(toward);
        if (d < best) best = d, patch = f;
    }
    if (patch < 0) return 1e300;
    double worst = 0;
    const ON_BrepFace& P = b.m_F[patch];
    for (int ti = 0; ti < P.OuterLoop()->m_ti.Count(); ++ti) {
        const ON_BrepEdge& e = *b.m_T[P.OuterLoop()->m_ti[ti]].Edge();
        if (e.m_ti.Count() != 2) continue;
        const int other = b.m_T[e.m_ti[0]].FaceIndexOf() == patch ? b.m_T[e.m_ti[1]].FaceIndexOf() : b.m_T[e.m_ti[0]].FaceIndexOf();
        for (double f : {0.25, 0.5, 0.75}) {
            const double t = e.Domain().ParameterAt(f);
            const ON_3dPoint p = e.PointAt(t);
            double u = 0, v = 0;
            dn::nearestOnSurface(*P.SurfaceOf(), p, u, v);
            ON_3dVector n = P.SurfaceOf()->NormalAt(u, v), T = e.TangentAt(t);
            ON_3dVector d = ON_CrossProduct(T, n);
            d.Unitize();
            if (d * (toward - p) < 0) d = -d;
            const double h = 0.01 / scale;
            const double kp = curvatureAlong(*P.SurfaceOf(), p, d, n, h), ks = curvatureAlong(*b.m_F[other].SurfaceOf(), p, -d, n, h);
            worst = std::max(worst, std::abs(kp - ks) / scale);
        }
    }
    return worst;
}

void say(const char* what, const dn::FilletResult& r, double t)
{
    std::printf("  39C1 %s: %s, %zu failed%s%s, %.0f ms\n", what, r.brep && r.failed.empty() ? "made" : "NOT made", r.failed.size(),
                r.why.empty() ? "" : ": ", r.why.empty() ? "" : r.why[0].c_str(), t);
}
}  // namespace

// Item 1: three blended edges meeting at a box corner: a corner patch (vertex blend), closed, G2 to the three strips.
TEST(c39c1_1_blend_box_corner)
{
    auto b = box(0, 0, 0, 10, 10, 10);
    const std::vector<int> three = {edgeAt(*b, P(5, 0, 10)), edgeAt(*b, P(10, 5, 10)), edgeAt(*b, P(10, 0, 5))};
    const auto t0 = std::chrono::steady_clock::now();
    auto r = dn::blendEdges(*b, three, 2, tol);
    say("blend box corner", r, ms(t0));
    CHECK(r.brep && r.failed.empty() && r.brep->IsSolid() && r.brep->IsValid());
    if (!r.brep) return;
    // 6 sides + 3 strips + 1 corner patch.
    CHECK(r.brep->m_F.Count() == 10);
    const double v = dn::meshVolume(*r.brep);
    // Less than the box, more than three 2 x 2 chamfers (1000 - 3 * 2 * 10 + corner).
    std::printf("  39C1 blend box corner: volume %.4f, %d faces\n", v, r.brep->m_F.Count());
    CHECK(v > 1000 - 3 * 2 * 10 && v < 999.9);
    const dn::RoundingReport rep = dn::roundingReport(*b, *r.brep, tol);
    std::printf("  39C1 blend box corner: %s\n", rep.text().c_str());
    // The seams at the box's other faces are its sharp edges (G0, 90 degrees); between the strips and the faces G2;
    // between the corner patch and the strips G1 at least, and the same curvature across inside them (the patch's
    // corners are where three faces meet: not measured there).
    CHECK(rep.gaps == 0 && rep.g2 >= 6 && rep.g1 + rep.g2 >= 9);
    const double jump = patchSeamCurvatureJump(*r.brep, P(10, 0, 10), 1.0 / 2);
    std::printf("  39C1 blend box corner: curvature jump across the patch's seams %.3g (of the blend's 1 / 2)\n", jump);
    CHECK(jump < 0.05);
    // All six other corners still as they were; the four edges at the corner's far ends also blended alongside.
    auto all = dn::blendEdges(*b, {edgeAt(*b, P(5, 0, 10)), edgeAt(*b, P(10, 5, 10)), edgeAt(*b, P(5, 10, 10)), edgeAt(*b, P(0, 5, 10))}, 2, tol);
    CHECK(all.brep && all.failed.empty() && all.brep->IsSolid());
}

// Item 3: BlendEdge's G2 lip round a square pocket and an obround slot: closed, the strips G2 to the flat faces.
TEST(c39c1_3_blend_lips)
{
    auto plate = box(0, 0, 0, 30, 20, 10);
    // The slot: an obround outline (two half circles of radius 4 joined by straight sides) pushed 7 up from z 4.
    ON_PolyCurve outline;
    outline.Append(new ON_LineCurve(P(8, 6, 4), P(22, 6, 4)));
    outline.Append(new ON_ArcCurve(ON_Arc(P(22, 6, 4), P(26, 10, 4), P(22, 14, 4))));
    outline.Append(new ON_LineCurve(P(22, 14, 4), P(8, 14, 4)));
    outline.Append(new ON_ArcCurve(ON_Arc(P(8, 14, 4), P(4, 10, 4), P(8, 6, 4))));
    std::string why;
    auto cutter = dn::extrudeCurve(outline, ON_3dVector(0, 0, 7), true, tol, why);
    CHECK(cutter && cutter->IsSolid());
    std::unique_ptr<ON_Brep> slot = cutter ? minus(*plate, *cutter) : nullptr;
    CHECK(slot != nullptr);
    auto pocket = minus(*plate, *box(8, 6, 4, 22, 14, 11));
    CHECK(pocket != nullptr);
    for (int which = 0; which < 2; ++which) {
        const ON_Brep* b = which == 0 ? pocket.get() : slot.get();
        if (!b) continue;
        std::vector<int> ring;  // the mouth: the edges at the top lying inside the plate's outline
        for (int e = 0; e < b->m_E.Count(); ++e) {
            const ON_BoundingBox bb = b->m_E[e].BoundingBox();
            if (std::abs(bb.m_min.z - 10) < 1e-6 && std::abs(bb.m_max.z - 10) < 1e-6 && bb.m_min.x > 1 && bb.m_max.x < 29 && bb.m_min.y > 1 &&
                bb.m_max.y < 19)
                ring.push_back(e);
        }
        CHECK(ring.size() >= 4);
        const auto t0 = std::chrono::steady_clock::now();
        auto r = dn::blendEdges(*b, ring, 1.5, tol);
        say(which == 0 ? "G2 lip, square pocket" : "G2 lip, slot", r, ms(t0));
        CHECK(r.brep && r.failed.empty() && r.brep->IsSolid() && r.brep->IsValid());
        if (!r.brep) continue;
        const dn::RoundingReport rep = dn::roundingReport(*b, *r.brep, tol);
        std::printf("  39C1   %s\n", rep.text().c_str());
        // Every seam of the new faces at least G1, those along the flat faces G2 (the corners' mitres of a square pocket
        // are where two strips cut each other: G0 there, as with fillets).
        CHECK(rep.gaps == 0 && rep.g2 >= 8);
    }
}

// Item 6: BooleanIntersection of a curved mass with nine floor slabs (33E's failure 5: over 120 s in the app).
TEST(c39c1_6_intersection_slabs)
{
    const double S = 1000;  // millimetres: a 40 m tower
    ON_PolyCurve profile;
    profile.Append(new ON_LineCurve(P(S * 0, 0, S * 0), P(S * 12, 0, S * 0)));
    ON_NurbsCurve bulge(3, false, 3, 3);
    bulge.m_knot[0] = bulge.m_knot[1] = 0;
    bulge.m_knot[2] = bulge.m_knot[3] = 1;
    bulge.SetCV(0, P(S * 12, 0, S * 0));
    bulge.SetCV(1, P(S * 20, 0, S * 20));
    bulge.SetCV(2, P(S * 9, 0, S * 40));
    profile.Append(bulge.DuplicateCurve());
    profile.Append(new ON_LineCurve(P(S * 9, 0, S * 40), P(S * 0, 0, S * 40)));
    std::string why;
    auto mass = dn::revolveCurve(profile, ON_Line(P(S * 0, 0, S * 0), P(S * 0, 0, S * 1)), 2 * ON_PI, tol, why);
    CHECK(mass && mass->IsSolid());
    if (!mass) return;
    std::vector<std::unique_ptr<ON_Brep>> slabs;
    std::vector<const ON_Brep*> second;
    for (int k = 0; k < 9; ++k) {
        slabs.push_back(box(-30 * S, -30 * S, (2 + 4 * k) * S, 30 * S, 30 * S, (2.3 + 4 * k) * S));
        second.push_back(slabs.back().get());
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::clock_t c0 = std::clock();
    dn::BooleanResult r = dn::booleanSets({mass.get()}, second, dn::BooleanOp::Intersection, tol);
    const double t = ms(t0), cpu = 1000.0 * double(std::clock() - c0) / CLOCKS_PER_SEC;
    double vol = 0;
    bool closed = true;
    const auto tm = std::chrono::steady_clock::now();
    for (const auto& b : r.breps) vol += dn::meshVolume(*b), closed = closed && b->IsSolid();
    const double meshing = ms(tm);
    std::printf("  39C1 intersection of a mass and 9 slabs: %zu solids%s, volume %.6g, %.0f ms; the pieces meshed in %.0f ms\n",
                r.breps.size(), r.error.empty() ? "" : (" (" + r.error + ")").c_str(), vol, t, meshing);
    CHECK(r.error.empty() && r.breps.size() == 9 && closed);
    // Each slab's piece pi r(z)^2 300 thick, r(z) the profile's radius: 1.69326e12 in all. Measured on the pieces' meshes:
    // one band round the tower (z 30000-30300) used to be left out of its mesh (its triangulation gave up), so the
    // pieces read 1.503e12 together, that one -2.4e10.
    const double exact = 1.693264561e12;
    CHECK(std::abs(vol - exact) < 1e-3 * exact);
    // The slabs chosen first, the mass second: the same pieces.
    const auto t1 = std::chrono::steady_clock::now();
    const std::clock_t c1 = std::clock();
    dn::BooleanResult q = dn::booleanSets(second, {mass.get()}, dn::BooleanOp::Intersection, tol);
    const double tq = ms(t1), cpuq = 1000.0 * double(std::clock() - c1) / CLOCKS_PER_SEC;
    double vq = 0;
    for (const auto& b : q.breps) vq += dn::meshVolume(*b);
    std::printf("  39C1 the same, slabs first: %zu solids, volume %.6g, %.0f ms\n", q.breps.size(), vq, tq);
    CHECK(q.error.empty() && q.breps.size() == 9 && std::abs(vq - exact) < 1e-3 * exact);
    // Quick: CPU time (the machine may be busy), 0.6 to 1 s each before card 39C1, about 0.3 to 0.4 s now.
    std::printf("  39C1   CPU %.0f ms and %.0f ms\n", cpu, cpuq);
    CHECK(cpu < 1500 && cpuq < 1500);
}

// Item 2: DNURBS's own kernel on a ring whose third edge at each corner turns the other way: a square pocket's mouth
// (outer edges, the pocket's inner corners concave), a boss's root (inner edges, the boss's corners convex).
TEST(c39c1_2_own_kernel_rings)
{
    auto plate = box(0, 0, 0, 20, 20, 10);
    auto pocket = minus(*plate, *box(5, 5, 4, 15, 15, 11));
    CHECK(pocket != nullptr);
    if (pocket) {
        const auto ring = ringAt(*pocket, 10, 5, 5, 15, 15);
        CHECK(ring.size() == 4);
        for (int kind = 0; kind < 3; ++kind) {
            const auto t0 = std::chrono::steady_clock::now();
            auto r = kind == 0 ? dn::filletEdges(*pocket, ring, 1, tol) : kind == 1 ? dn::chamferEdges(*pocket, ring, 1, tol) : dn::blendEdges(*pocket, ring, 1, tol);
            say(kind == 0 ? "pocket mouth fillet (own)" : kind == 1 ? "pocket mouth chamfer (own)" : "pocket mouth blend", r, ms(t0));
            CHECK(r.brep && r.failed.empty() && r.brep->IsSolid() && r.brep->IsValid());
            if (r.brep) {
                const double v0 = dn::meshVolume(*pocket), v = dn::meshVolume(*r.brep);
                std::printf("  39C1   volume %.4f -> %.4f, %d faces\n", v0, v, r.brep->m_F.Count());
                CHECK(v < v0 - 1 && v > v0 - 40);
            }
        }
    }
    auto boss = plus(*plate, *box(5, 5, 10, 15, 15, 16));
    CHECK(boss != nullptr);
    if (boss) {
        const auto ring = ringAt(*boss, 10, 5, 5, 15, 15);
        CHECK(ring.size() == 4);
        for (int kind = 0; kind < 3; ++kind) {
            const auto t0 = std::chrono::steady_clock::now();
            auto r = kind == 0 ? dn::filletEdges(*boss, ring, 1, tol) : kind == 1 ? dn::chamferEdges(*boss, ring, 1, tol) : dn::blendEdges(*boss, ring, 1, tol);
            say(kind == 0 ? "boss root fillet (own)" : kind == 1 ? "boss root chamfer (own)" : "boss root blend", r, ms(t0));
            CHECK(r.brep && r.failed.empty() && r.brep->IsSolid() && r.brep->IsValid());
            if (r.brep) {
                const double v0 = dn::meshVolume(*boss), v = dn::meshVolume(*r.brep);
                std::printf("  39C1   volume %.4f -> %.4f, %d faces\n", v0, v, r.brep->m_F.Count());
                CHECK(v > v0 + 1 && v < v0 + 40);
            }
        }
    }
}
