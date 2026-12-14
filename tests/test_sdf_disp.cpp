// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-DISP (docs/commands/batch54_plan.md, "SDF-DISP 完成"): sampled parts with blends wider than their grid's
// room. Outside a sampled grid the distance never overstates (a march stepped through the seam), and SDFEdit samples a
// part again with room for the blend, so a blend of twice the old room and more is smooth and closed.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <random>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshHealth.h"
#include "core/Sdf.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

// A closed sphere of 2 * rings * segs triangles round `c`.
ON_Mesh sphereDisp(ON_3dPoint c, double r, int rings = 48, int segs = 96)
{
    ON_Mesh m;
    m.SetVertex(0, c + ON_3dVector(0, 0, r));
    for (int j = 1; j < rings; ++j)
        for (int i = 0; i < segs; ++i) {
            const double th = ON_PI * j / rings, ph = 2 * ON_PI * i / segs;
            m.SetVertex(m.VertexCount(), c + ON_3dVector(r * std::sin(th) * std::cos(ph), r * std::sin(th) * std::sin(ph), r * std::cos(th)));
        }
    const int south = m.VertexCount();
    m.SetVertex(south, c - ON_3dVector(0, 0, r));
    auto at = [&](int j, int i) { return 1 + (j - 1) * segs + (i % segs); };
    for (int i = 0; i < segs; ++i) m.SetTriangle(m.FaceCount(), 0, at(1, i), at(1, i + 1));
    for (int j = 1; j < rings - 1; ++j)
        for (int i = 0; i < segs; ++i) {
            m.SetTriangle(m.FaceCount(), at(j, i), at(j + 1, i), at(j + 1, i + 1));
            m.SetTriangle(m.FaceCount(), at(j, i), at(j + 1, i + 1), at(j, i + 1));
        }
    for (int i = 0; i < segs; ++i) m.SetTriangle(m.FaceCount(), south, at(rings - 1, i + 1), at(rings - 1, i));
    m.ComputeVertexNormals();
    return m;
}

dn::SdfNode fieldPart(const ON_Mesh& m, int cells, bool withSource, const char* name)
{
    dn::SdfNode p;
    p.shape = dn::SdfShape::Field;
    p.name = name;
    p.field = dn::sdfFieldFromMeshes({&m}, cells);
    if (withSource) p.source = std::make_shared<const ON_Mesh>(m);
    return p;
}

dn::SdfNode spherePart(ON_3dPoint c, double r)
{
    dn::SdfNode p;
    p.shape = dn::SdfShape::Sphere;
    p.size = ON_3dVector(r, r, r);
    p.xform = ON_Xform::TranslationTransformation(ON_3dVector(c));
    return p;
}

double volumeDisp(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const ON_3dVector a(m.Vertex(mf.vi[0])), b(m.Vertex(mf.vi[1])), c(m.Vertex(mf.vi[2]));
        v += ON_DotProduct(a, ON_CrossProduct(b, c)) / 6;
        if (mf.IsQuad()) v += ON_DotProduct(a, ON_CrossProduct(c, ON_3dVector(m.Vertex(mf.vi[3])))) / 6;
    }
    return std::abs(v);
}

double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

}  // namespace

// Outside a sampled grid the value is never more than the true distance (beyond the grid's own error at its side).
TEST(sdf_disp_far_field_never_overstates)
{
    const ON_Mesh ball = sphereDisp(ON_3dPoint(0, 0, 0), 10);
    // A long thin bar too: off its ends the old estimate (the side's value plus the way out) overstated most.
    ON_Mesh bar;
    {
        const double lx = 30, ly = 3, lz = 3;
        const ON_3dPoint v[8] = {ON_3dPoint(-lx, -ly, -lz), ON_3dPoint(lx, -ly, -lz), ON_3dPoint(lx, ly, -lz),
                                 ON_3dPoint(-lx, ly, -lz),  ON_3dPoint(-lx, -ly, lz), ON_3dPoint(lx, -ly, lz),
                                 ON_3dPoint(lx, ly, lz),    ON_3dPoint(-lx, ly, lz)};
        for (const ON_3dPoint& p : v) bar.SetVertex(bar.VertexCount(), p);
        const int f[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                              {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
        for (const auto& t : f) bar.SetTriangle(bar.FaceCount(), t[0], t[1], t[2]);
    }
    for (const ON_Mesh* m : std::initializer_list<const ON_Mesh*>{&ball, &bar}) {
        dn::SdfTree t;
        t.root.children.push_back(fieldPart(*m, 48, false, "F"));
        const dn::ScalarGrid& g = *t.root.children[0].field;
        const dn::TriangleTree tree(dn::trianglesOfMeshes({m}));
        const ON_3dPoint lo = g.origin, hi = g.node(g.nx - 1, g.ny - 1, g.nz - 1);
        // The grid's own error on its sides (the distance transform's values out there are a little more).
        double sideErr = 0;
        for (size_t k = 0; k < g.nz; ++k)
            for (size_t j = 0; j < g.ny; ++j)
                for (size_t i = 0; i < g.nx; ++i) {
                    if (i && j && k && i + 1 < g.nx && j + 1 < g.ny && k + 1 < g.nz) continue;
                    const ON_3dPoint p = g.node(i, j, k);
                    sideErr = std::max(sideErr, double(g.v[g.at(i, j, k)]) - tree.nearest(p).distance);
                }
        std::mt19937 rng(7);
        std::uniform_real_distribution<double> u(-1, 1);
        const ON_3dVector span = hi - lo;
        double worstNew = -1e9, worstOld = -1e9;
        int n = 0;
        while (n < 4000) {
            const ON_3dPoint p = lo + ON_3dVector((0.5 + 1.5 * u(rng)) * span.x, (0.5 + 1.5 * u(rng)) * span.y, (0.5 + 1.5 * u(rng)) * span.z);
            if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z) continue;
            ++n;
            const double truth = tree.nearest(p).distance;
            const double d = dn::sdfDistance(t, p);
            const ON_3dPoint c(std::clamp(p.x, lo.x, hi.x), std::clamp(p.y, lo.y, hi.y), std::clamp(p.z, lo.z, hi.z));
            const double old = g.sample(c) + p.DistanceTo(c);
            worstNew = std::max(worstNew, d - truth);
            worstOld = std::max(worstOld, old - truth);
        }
        std::printf("    grid %zux%zux%zu h %.3f: side error %.3f; outside, most over the truth: now %.3f (before %.3f)\n", g.nx,
                    g.ny, g.nz, g.h, sideErr, worstNew, worstOld);
        // Between the side's nodes the interpolated value can be up to a cell more than the truth there.
        CHECK(worstNew <= std::max(sideErr, 0.0) + g.h);
        CHECK(worstOld > worstNew);
    }
}

// Two balls, sampled, joined with a blend of 2x and 6x the old room (three steps): SDFEdit's fitting grows both grids
// so the seam matches the same blend of two exact spheres, and the mesh is closed.
TEST(sdf_disp_blend_grows_fields)
{
    const double r = 10;
    const ON_3dPoint a(0, 0, 0), b(22, 0, 0);  // 2 apart: both blends bridge the gap
    const ON_Mesh ma = sphereDisp(a, r), mb = sphereDisp(b, r);
    for (const double times : {2.0, 6.0}) {
        dn::SdfTree t;
        t.root.children.push_back(fieldPart(ma, 48, true, "A"));
        t.root.children.push_back(fieldPart(mb, 48, true, "B"));
        const double h = t.root.children[0].field->h;
        const double k = times * 3 * h;
        t.root.children[1].blend = k;
        dn::SdfTree exact;
        exact.root.children.push_back(spherePart(a, r));
        exact.root.children.push_back(spherePart(b, r));
        exact.root.children[1].blend = k;
        // Points on the exact seam's surface, round the gap.
        auto seamError = [&](const dn::SdfTree& tt) {
            double worst = 0;
            for (int i = 0; i < 64; ++i)
                for (int j = 0; j < 16; ++j) {
                    const double ph = 2 * ON_PI * i / 64, x = 11 + (j - 7.5) * 0.6;
                    // walk out from the axis to the exact surface
                    double lo = 0, hi = 3 * r;
                    for (int s = 0; s < 60; ++s) {
                        const double m = 0.5 * (lo + hi);
                        (dn::sdfDistance(exact, ON_3dPoint(x, m * std::cos(ph), m * std::sin(ph))) < 0 ? lo : hi) = m;
                    }
                    const ON_3dPoint p(x, lo * std::cos(ph), lo * std::sin(ph));
                    // (with no bridge across the gap the walk stops on the axis: the values are compared there too)
                    worst = std::max(worst, std::abs(dn::sdfDistance(tt, p) - dn::sdfDistance(exact, p)));
                }
            return worst;
        };
        const double before = seamError(t);
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SdfFieldFit fit = dn::sdfFitFieldsToBlends(t);
        const double secs = since(t0);
        const double after = seamError(t);
        std::printf("    blend %.3f (%.0fx the old room %.3f): grown %d, %zu -> %zu grid points, %.2f s; seam off the exact "
                    "spheres' by %.3f before, %.3f after\n",
                    k, times, 3 * h, fit.grown, fit.nodesBefore, fit.nodesAfter, secs, before, after);
        CHECK(fit.grown == 2 && fit.notes.empty());
        CHECK(after < 0.5 * h + 0.05);  // within the sphere meshes' faceting and the grid's interpolation
        CHECK(after < before);
        // Fitting again changes nothing.
        CHECK(dn::sdfFitFieldsToBlends(t).grown == 0);
        const ON_Mesh m = dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation);
        const ON_Mesh me = dn::sdfObjectMesh(exact, ON_Xform::IdentityTransformation);
        const double v = volumeDisp(m), ve = volumeDisp(me);
        std::printf("    mesh %d faces, closed %d, volume %.1f (exact spheres' %.1f)\n", m.FaceCount(),
                    int(dn::meshHealth(m).closedSolid()), v, ve);
        CHECK(dn::meshHealth(m).closedSolid());
        CHECK(std::abs(v - ve) < 0.02 * ve);
    }
}

// A part with no original object cannot be sampled again: it is named, and nothing is changed.
TEST(sdf_disp_no_source_says_so)
{
    const ON_Mesh ma = sphereDisp(ON_3dPoint(0, 0, 0), 10), mb = sphereDisp(ON_3dPoint(24, 0, 0), 10);
    dn::SdfTree t;
    t.root.children.push_back(fieldPart(ma, 48, false, "Shell A"));
    t.root.children.push_back(fieldPart(mb, 48, true, "B"));
    t.root.children[1].blend = 12;
    const auto before = t.root.children[0].field;
    const dn::SdfFieldFit fit = dn::sdfFitFieldsToBlends(t);
    for (const auto& n : fit.notes) std::printf("    %s\n", n.c_str());
    CHECK(fit.grown == 1 && fit.notes.size() == 1 && fit.notes[0].find("Shell A") != std::string::npos);
    CHECK(t.root.children[0].field == before);
    // No blend: nothing to do.
    t.root.children[1].blend = 0;
    CHECK(dn::sdfFitFieldsToBlends(t).grown == 0);
}

// Through SDFEdit: setting a wide Blend on a sampled object says what it did on the command line.
TEST(sdf_disp_sdfedit_blend_resamples)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const dn::ObjectId a = doc.add(sphereDisp(ON_3dPoint(0, 0, 0), 10, 24, 48));
    const dn::ObjectId b = doc.add(sphereDisp(ON_3dPoint(24, 0, 0), 10, 24, 48));
    doc.setSelection({a, b});
    run.start("SDFFromObjects", "Cells=48");
    run.input(dn::Input::enter());
    dn::ObjectId sdf = 0;
    for (const auto& o : doc.objects())
        if (o.geometry && dn::isSdf(*o.geometry)) sdf = o.id;
    CHECK(sdf != 0);
    doc.setSelection({sdf});
    said.clear();
    run.start("SDFEdit", "");
    run.input(dn::Input::typed("Part=1"));
    run.input(dn::Input::typed("Blend=12"));
    std::printf("    %s", said.c_str());
    CHECK(said.find("Sampled 2 part(s) again") != std::string::npos);
    run.input(dn::Input::enter());
}

