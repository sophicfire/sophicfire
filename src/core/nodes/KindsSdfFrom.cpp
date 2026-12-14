// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): curves and meshes made into SDFs, so they melt
// into other SDFs with SDF Union's Blend. SDF from Curve: a tube round curves, its radius going from Radius at the start
// to End Radius at the end, sampled into a distance grid; SDF from Mesh: a mesh's signed distance (inside by winding
// number, so a mesh with small holes still has an inside) sampled into a grid. Both travel as an SDF Field part
// (core/Sdf.h), like the other SDF nodes' values. Our own code.
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/Interrupt.h"
#include "core/Sdf.h"
#include "core/Tr.h"
#include "core/VoxelField.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

Value carryGrid(std::shared_ptr<const ScalarGrid> grid, const char* name)
{
    SdfNode part;
    part.shape = SdfShape::Field;
    part.name = name;
    part.field = std::move(grid);
    SdfTree t;
    t.root.children.push_back(std::move(part));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

bool stopped(RunArgs& a) { return (a.ctx.cancel && a.ctx.cancel->load()) || dn::interrupted(); }

struct Seg {
    ON_3dPoint a, b;
    double ra = 1, rb = 1;
};

// Distance from p to a segment whose radius goes from ra to rb (the radius taken where the nearest point is).
double segDistance(const Seg& s, const ON_3dPoint& p)
{
    const ON_3dVector d = s.b - s.a;
    const double len2 = d * d;
    double t = len2 > 0 ? ((p - s.a) * d) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const ON_3dPoint q = s.a + t * d;
    return p.DistanceTo(q) - (s.ra + (s.rb - s.ra) * t);
}

NodeKind sdfFromCurve()
{
    NodeKind k = kind("sdf.curve", "SDF from Curve", "SDF");
    k.inputs = {whole("Curves", Type::Geometry), in("Radius", Type::Number, num(1)), in("End Radius", Type::Number, num(-1)),
                in("Cells", Type::Integer, integer(80))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const double r0 = number(a.in[1]);
        double r1 = number(a.in[2]);
        if (!std::isfinite(r0) || !(r0 > 0)) return error = tr("Radius must be more than 0."), false;
        if (!std::isfinite(r1) || r1 < 0) r1 = r0;
        const int cells = int(std::clamp<long long>(integerOf(a.in[3]), 16, 256));
        // The curves as segments, each knowing its radius (by length along its curve).
        std::vector<Seg> segs;
        ON_BoundingBox box;
        for (const Value& v : a.in[0]) {
            const auto* c = ON_Curve::Cast(geometryOf(v));
            if (!c) continue;
            const int n = 400;
            std::vector<ON_3dPoint> pts;
            std::vector<double> along;
            double len = 0;
            for (int i = 0; i <= n; ++i) {
                const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(double(i) / n));
                if (!pts.empty()) len += p.DistanceTo(pts.back());
                pts.push_back(p), along.push_back(len);
            }
            if (len <= 0) continue;
            for (int i = 0; i < n; ++i) {
                Seg s{pts[size_t(i)], pts[size_t(i + 1)], r0 + (r1 - r0) * along[size_t(i)] / len, r0 + (r1 - r0) * along[size_t(i + 1)] / len};
                segs.push_back(s);
                box.Set(s.a, true), box.Set(s.b, true);
            }
        }
        if (segs.empty()) return error = tr("Curves takes curves (a tube is made round each)."), false;
        const double rmax = std::max(r0, r1);
        box.m_min -= ON_3dVector(rmax, rmax, rmax), box.m_max += ON_3dVector(rmax, rmax, rmax);
        const double h = gridStepFor(box, cells);
        auto g = std::make_shared<ScalarGrid>(ScalarGrid::over(box, h, 3 * h));
        if (g->count() > 20000000) return error = tr("The grid would be too large: fewer Cells."), false;
        // Segments in buckets of a coarse grid, so each node looks only at the segments near it; further than the band
        // a node keeps the band (a distance that is too small is safe for an SDF).
        const double band = rmax + 4 * h;
        const double bs = std::max(band, h * 4);
        const int bx = std::max(1, int(std::ceil((g->nx - 1) * h / bs))), by = std::max(1, int(std::ceil((g->ny - 1) * h / bs))),
                  bz = std::max(1, int(std::ceil((g->nz - 1) * h / bs)));
        std::vector<std::vector<int>> buckets(size_t(bx) * size_t(by) * size_t(bz));
        auto bucketOf = [&](const ON_3dPoint& p, int& i, int& j, int& k2) {
            i = std::clamp(int((p.x - g->origin.x) / bs), 0, bx - 1);
            j = std::clamp(int((p.y - g->origin.y) / bs), 0, by - 1);
            k2 = std::clamp(int((p.z - g->origin.z) / bs), 0, bz - 1);
        };
        for (size_t s = 0; s < segs.size(); ++s) {
            int i0, j0, k0, i1, j1, k1;
            ON_3dPoint lo(std::min(segs[s].a.x, segs[s].b.x), std::min(segs[s].a.y, segs[s].b.y), std::min(segs[s].a.z, segs[s].b.z));
            ON_3dPoint hi(std::max(segs[s].a.x, segs[s].b.x), std::max(segs[s].a.y, segs[s].b.y), std::max(segs[s].a.z, segs[s].b.z));
            bucketOf(lo, i0, j0, k0), bucketOf(hi, i1, j1, k1);
            for (int kk = k0; kk <= k1; ++kk)
                for (int jj = j0; jj <= j1; ++jj)
                    for (int ii = i0; ii <= i1; ++ii) buckets[(size_t(kk) * size_t(by) + size_t(jj)) * size_t(bx) + size_t(ii)].push_back(int(s));
        }
        g->v.assign(g->count(), float(band));
        for (size_t kz = 0; kz < g->nz; ++kz) {
            if (stopped(a)) return error = tr("Stopped."), false;
            for (size_t jy = 0; jy < g->ny; ++jy)
                for (size_t ix = 0; ix < g->nx; ++ix) {
                    const ON_3dPoint p = g->node(ix, jy, kz);
                    int i, j, k2;
                    bucketOf(p, i, j, k2);
                    double best = band;
                    for (int kk = std::max(0, k2 - 1); kk <= std::min(bz - 1, k2 + 1); ++kk)
                        for (int jj = std::max(0, j - 1); jj <= std::min(by - 1, j + 1); ++jj)
                            for (int ii = std::max(0, i - 1); ii <= std::min(bx - 1, i + 1); ++ii)
                                for (int s : buckets[(size_t(kk) * size_t(by) + size_t(jj)) * size_t(bx) + size_t(ii)])
                                    best = std::min(best, segDistance(segs[size_t(s)], p));
                    g->v[g->at(ix, jy, kz)] = float(best);
                }
        }
        a.out[0].push_back(carryGrid(g, "Curve"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Curves made into an SDF: a round tube along each, Radius thick at the start and End Radius at the end (-1: the same), sampled on a grid of about Cells along its longest side; melt it into other SDFs with SDF Union's Blend"));
    return k;
}

NodeKind sdfFromMesh()
{
    NodeKind k = kind("sdf.from_mesh", "SDF from Mesh", "SDF");
    k.inputs = {in("Mesh", Type::Geometry), in("Cells", Type::Integer, integer(80)), in("Offset", Type::Number, num(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto* m = ON_Mesh::Cast(geometryOf(a.in[0]));
        if (!m || m->m_F.Count() == 0) return error = tr("Mesh takes a mesh (a closed one has an inside; Mesh Brep turns a solid into one)."), false;
        const double offset = number(a.in[2]);
        if (!std::isfinite(offset)) return error = tr("Offset must be a finite number."), false;
        const int cells = int(std::clamp<long long>(integerOf(a.in[1]), 16, 256));
        TriangleTree tree(trianglesOfMeshes({m}));
        SolidFieldSettings s;
        s.cells = cells;
        s.pad = std::max(0.0, offset) + 0;  // three steps more by default
        auto cancel = a.ctx.cancel;
        ScalarGrid g = solidSignedDistance(tree, s, [cancel](double) { return !(cancel && cancel->load()) && !dn::interrupted(); });
        if (g.count() == 0) return error = stopped(a) ? tr("Stopped.") : tr("The mesh gave no distances."), false;
        // positive inside there; an SDF is negative inside
        for (float& v : g.v) v = -v - float(offset);
        a.out[0].push_back(carryGrid(std::make_shared<ScalarGrid>(std::move(g)), "Mesh"));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "A mesh made into an SDF (its signed distance on a grid of about Cells along its longest side; inside by winding number, so small holes are bridged), grown by Offset; melt it into other SDFs with SDF Union's Blend"));
    return k;
}

}  // namespace

[[maybe_unused]] const bool sdfFromKindsAdded = addKindSource([] { return std::vector<NodeKind>{sdfFromCurve(), sdfFromMesh()}; });

}  // namespace dn::nodes::kindlib
