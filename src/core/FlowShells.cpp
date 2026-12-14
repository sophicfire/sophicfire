// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): FlowBlob (blocks to a SubD mass at the blocks' size)
// and ShellRoof (a thin shell on a few supports, nudged toward 52B's compression-only form). See FlowForms.h.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <numeric>

#include "core/FlowForms.h"
#include "core/SurfaceTools.h"
#include "core/StructureFunicular.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn::flow {

namespace {

std::unique_ptr<ON_Brep> brepOfSurface(ON_Surface* s)
{
    auto b = std::make_unique<ON_Brep>();
    if (!b->Create(s)) {
        delete s;
        return nullptr;
    }
    return b->IsValid() ? std::move(b) : nullptr;
}

}  // namespace

// A surface through a grid of points (rows along u), cubic both ways (curvature zero at its edges). FlowForms.h.
std::unique_ptr<ON_NurbsSurface> surfaceThroughGrid(const std::vector<std::vector<ON_3dPoint>>& g)
{
    const int nu = int(g.size()), nv = nu ? int(g[0].size()) : 0;
    if (nu < 2 || nv < 2) return nullptr;
    std::vector<double> pu(static_cast<size_t>(nu)), pv(static_cast<size_t>(nv));
    for (int i = 0; i < nu; ++i) pu[size_t(i)] = double(i) / (nu - 1);
    for (int j = 0; j < nv; ++j) pv[size_t(j)] = double(j) / (nv - 1);
    // Each row (fixed i) through its points along v, then the control point columns through the rows along u.
    std::vector<std::unique_ptr<ON_NurbsCurve>> rows;
    for (int i = 0; i < nu; ++i) {
        auto c = interpolateCubic(g[size_t(i)], pv);
        if (!c) return nullptr;
        rows.push_back(std::move(c));
    }
    const int cv = rows[0]->CVCount();
    std::vector<std::unique_ptr<ON_NurbsCurve>> cols;
    for (int j = 0; j < cv; ++j) {
        std::vector<ON_3dPoint> col;
        for (const auto& r : rows) {
            ON_3dPoint p;
            r->GetCV(j, p);
            col.push_back(p);
        }
        auto c = interpolateCubic(col, pu);
        if (!c) return nullptr;
        cols.push_back(std::move(c));
    }
    const int cu = cols[0]->CVCount();
    auto s = std::make_unique<ON_NurbsSurface>(3, false, 4, 4, cu, cv);
    for (int i = 0; i < cols[0]->KnotCount(); ++i) s->SetKnot(0, i, cols[0]->Knot(i));
    for (int j = 0; j < rows[0]->KnotCount(); ++j) s->SetKnot(1, j, rows[0]->Knot(j));
    for (int i = 0; i < cu; ++i)
        for (int j = 0; j < cv; ++j) {
            ON_3dPoint p;
            cols[size_t(j)]->GetCV(i, p);
            s->SetCV(i, j, p);
        }
    return s->IsValid() ? std::move(s) : nullptr;
}

namespace {

ON_3dVector up() { return ON_3dVector::ZAxis; }

// The heights of the grid moved `nudge` of the way to the found form's (vertically under or over each point).
void nudgeGrid(std::vector<std::vector<ON_3dPoint>>& g, const ON_Mesh& found, double nudge, const std::vector<ON_3dPoint>& held, double heldR)
{
    const TriangleTree tree(trianglesOfMeshes({&found}));
    const ON_BoundingBox box = tree.box();
    const double lift = box.Diagonal().Length() + 1;
    const size_t nu = g.size(), nv = nu ? g[0].size() : 0;
    // The height change at each grid point (read off the found net's flat triangles), then smoothed inside a few rounds:
    // read point by point it rippled the zebra stripes.
    std::vector<std::vector<double>> dz(nu, std::vector<double>(nv, 0.0));
    std::vector<std::vector<char>> fixed(nu, std::vector<char>(nv, 0));
    for (size_t i = 0; i < nu; ++i)
        for (size_t j = 0; j < nv; ++j) {
            const ON_3dPoint& p = g[i][j];
            for (const ON_3dPoint& h : held) fixed[i][j] = fixed[i][j] || ON_2dVector(p.x - h.x, p.y - h.y).Length() < heldR;
            double t = 0;
            if (fixed[i][j] || !tree.ray(ON_3dPoint(p.x, p.y, box.m_max.z + lift), -up(), t)) continue;
            dz[i][j] = nudge * (box.m_max.z + lift - t - p.z);
        }
    for (int round = 0; round < 12; ++round) {
        auto next = dz;
        for (size_t i = 1; i + 1 < nu; ++i)
            for (size_t j = 1; j + 1 < nv; ++j)
                if (!fixed[i][j]) next[i][j] = 0.5 * dz[i][j] + 0.125 * (dz[i - 1][j] + dz[i + 1][j] + dz[i][j - 1] + dz[i][j + 1]);
        dz.swap(next);
    }
    for (size_t i = 0; i < nu; ++i)
        for (size_t j = 0; j < nv; ++j) g[i][j].z += dz[i][j];
}

struct Reading {
    bool ok = false;
    double p90 = -1, max = -1;
    std::string level, error;
    ON_Mesh found;
    bool needSupports = false;
};
Reading readFunicular(const ON_Brep& form, const std::vector<ON_3dPoint>& supports, const ShellRoofOptions& o)
{
    structure::FunicularRequest rq;
    rq.forms.push_back(std::shared_ptr<const ON_Geometry>(form.Duplicate()));
    rq.supports = supports;
    rq.mode = structure::FunicularMode::Compression;
    rq.nodes = std::clamp(o.density, structure::kFunicularNodesMin, structure::kFunicularNodesMax);
    rq.metersPerUnit = o.metersPerUnit;
    rq.marks = 0;
    const structure::FunicularResult r = structure::funicular(rq);
    Reading out;
    out.ok = r.ok;
    out.error = r.error;
    out.needSupports = r.needSupports;
    if (!r.ok) return out;
    out.p90 = r.p90Share, out.max = r.maxShare, out.level = structure::deviationLevelKey(r.level);
    out.found = r.found;
    return out;
}

// The roof's surface from its grid, nudged, read again and checked; shared by both entries.
void finishRoof(ShellRoofResult& r, std::vector<std::vector<ON_3dPoint>> grid, const std::vector<ON_3dPoint>& supports, const ShellRoofOptions& o,
                double tol, const ON_Brep& design)
{
    const auto t0 = std::chrono::steady_clock::now();
    const double nudge = std::clamp(o.nudge, 0.0, 1.0);
    r.nudge = nudge;
    ON_BoundingBox gb;
    for (const auto& row : grid)
        for (const auto& p : row) gb.Set(p, true);
    const double size = gb.Diagonal().Length();
    const Reading before = readFunicular(design, supports, o);
    if (!before.ok) {
        r.error = before.needSupports ? "Nothing touches the ground: give the supports (points)." : "The compression-only form could not be found: " + before.error;
        return;
    }
    r.p90Before = before.p90, r.maxBefore = before.max, r.readingBefore = before.level;
    std::unique_ptr<ON_Brep> surface;
    if (nudge > 0) {
        nudgeGrid(grid, before.found, nudge, supports, size * 0.01);
        auto s = surfaceThroughGrid(grid);
        if (!s) {
            r.error = "The nudged roof could not be fitted.";
            return;
        }
        surface = brepOfSurface(s.release());
        if (!surface) {
            r.error = "The nudged roof is not a valid surface.";
            return;
        }
        const Reading after = readFunicular(*surface, supports, o);
        if (after.ok) r.p90After = after.p90, r.maxAfter = after.max, r.readingAfter = after.level;
    } else {
        auto s = surfaceThroughGrid(grid);
        surface = s ? brepOfSurface(s.release()) : std::unique_ptr<ON_Brep>(design.Duplicate());
        r.p90After = r.p90Before, r.maxAfter = r.maxBefore, r.readingAfter = r.readingBefore;
    }
    r.surface = std::unique_ptr<ON_Brep>(surface->Duplicate());
    if (o.thickness > 0) {
        // Thickened in the grid's own structure (OffsetSrf's fit within the model's tolerance made 108 x 107 points a
        // face): the grid moved half the thickness each way along the surface's normals, fitted the same way, the four
        // sides ruled between the two faces' edges, joined.
        std::unique_ptr<ON_Brep> solid;
        const ON_Surface* mid = surface->m_F[0].SurfaceOf();
        const int nu = int(grid.size()), nv = nu ? int(grid[0].size()) : 0;
        if (mid && nu > 1 && nv > 1) {
            const ON_Interval du = mid->Domain(0), dv = mid->Domain(1);
            std::vector<std::vector<ON_3dPoint>> top = grid, bottom = grid;
            for (int i = 0; i < nu; ++i)
                for (int j = 0; j < nv; ++j) {
                    double u = du.ParameterAt(double(i) / (nu - 1)), v = dv.ParameterAt(double(j) / (nv - 1));
                    ON_3dVector n = mid->NormalAt(u, v);
                    if (n.z < 0) n = -n;
                    const ON_3dPoint p = mid->PointAt(u, v);
                    top[size_t(i)][size_t(j)] = p + 0.5 * o.thickness * n;
                    bottom[size_t(i)][size_t(j)] = p - 0.5 * o.thickness * n;
                }
            auto st = surfaceThroughGrid(top), sb = surfaceThroughGrid(bottom);
            if (st && sb) {
                std::vector<std::unique_ptr<ON_Brep>> faces;
                for (int dir = 0; dir < 2; ++dir)
                    for (int side = 0; side < 2; ++side) {
                        const double c = side ? st->Domain(dir).Max() : st->Domain(dir).Min();
                        std::unique_ptr<ON_Curve> a(st->IsoCurve(1 - dir, c)), b(sb->IsoCurve(1 - dir, c));
                        auto rs = std::make_unique<ON_NurbsSurface>();
                        if (a && b && rs->CreateRuledSurface(*a, *b)) faces.push_back(brepOfSurface(rs.release()));
                    }
                faces.push_back(brepOfSurface(st.release()));
                faces.push_back(brepOfSurface(sb.release()));
                std::vector<const ON_Brep*> ptrs;
                for (const auto& f : faces)
                    if (f) ptrs.push_back(f.get());
                JoinBrepsResult j = joinBreps(ptrs, std::max(tol, o.thickness * 1e-3));
                if (ptrs.size() == 6 && j.breps.size() == 1 && j.breps.front() && j.breps.front()->IsSolid()) solid = std::move(j.breps.front());
            }
        }
        if (!solid) r.notes.push_back("not thickened (its faces did not close up): the surface is given");
        r.brep = solid ? std::move(solid) : std::move(surface);
    } else {
        r.brep = std::move(surface);
    }
    QualityOptions q = o.quality;
    q.singleFace = o.thickness <= 0;
    if (o.checkQuality) r.quality = checkQuality(*r.surface, q, tol);
    if (o.checkQuality && o.thickness > 0 && r.brep->m_F.Count() > 1) {
        // The solid's crossings matter too (a thickness past the bend radius folds the inner face).
        QualityOptions qs = q;
        qs.singleFace = false;
        const Quality solid = checkQuality(*r.brep, qs, tol);
        if (solid.selfIntersects) r.quality.problems.push_back("the thickened shell crosses itself near the tightest bend (thinner, or a larger radius)");
    }
    r.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

// ------------------------------------------------------------------------------------------------- ShellRoof
// Card 59D2: the shell is a height field over its plan, trimmed by its free edges. Each edge is designed first as a
// curve: an arc in plan bowing in between two supports, rising as a catenary-like arch (steep at its feet, taut over
// the middle). The surface is a thin-plate spline through those arches and through an inflated-cushion inside, fitted
// on a plan grid and trimmed by the arcs: a support is a corner of the trim (two arches meeting), not a squeezed corner
// of a four-sided patch (59B's grid folded there), and the edges are the arches themselves.
namespace {

// z(x, y) = a0 + a1 x + a2 y + sum w_i r_i^2 log r_i (plan coordinates moved to `o` and scaled by 1 / L).
struct PlanSpline {
    std::vector<ON_2dPoint> c;
    std::vector<double> w;
    double a[3] = {0, 0, 0};
    ON_2dPoint o;
    double L = 1;
    static double phi(double r2) { return r2 > 1e-300 ? 0.5 * r2 * std::log(r2) : 0.0; }
    ON_2dPoint local(double x, double y) const { return ON_2dPoint((x - o.x) / L, (y - o.y) / L); }
    double at(double x, double y) const
    {
        const ON_2dPoint p = local(x, y);
        double z = a[0] + a[1] * p.x + a[2] * p.y;
        for (size_t i = 0; i < c.size(); ++i) z += w[i] * phi((p.x - c[i].x) * (p.x - c[i].x) + (p.y - c[i].y) * (p.y - c[i].y));
        return z;
    }
    // Through the points (each with a smoothing `lambda`: 0 passes through it).
    bool fit(const std::vector<ON_3dPoint>& pts, const std::vector<double>& lambda)
    {
        const size_t n = pts.size(), N = n + 3;
        if (n < 3) return false;
        c.clear();
        for (const auto& p : pts) c.push_back(local(p.x, p.y));
        std::vector<double> A(N * N, 0.0), b(N, 0.0);
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = 0; j < n; ++j)
                A[i * N + j] = phi((c[i].x - c[j].x) * (c[i].x - c[j].x) + (c[i].y - c[j].y) * (c[i].y - c[j].y));
            A[i * N + i] += lambda[i];
            const double P[3] = {1, c[i].x, c[i].y};
            for (size_t k = 0; k < 3; ++k) A[i * N + n + k] = A[(n + k) * N + i] = P[k];
            b[i] = pts[i].z;
        }
        // Gaussian elimination, partial pivoting.
        for (size_t col = 0; col < N; ++col) {
            size_t piv = col;
            for (size_t r = col + 1; r < N; ++r)
                if (std::fabs(A[r * N + col]) > std::fabs(A[piv * N + col])) piv = r;
            if (!(std::fabs(A[piv * N + col]) > 1e-14)) return false;
            if (piv != col) {
                for (size_t k = 0; k < N; ++k) std::swap(A[col * N + k], A[piv * N + k]);
                std::swap(b[col], b[piv]);
            }
            for (size_t r = col + 1; r < N; ++r) {
                const double f = A[r * N + col] / A[col * N + col];
                if (f == 0) continue;
                for (size_t k = col; k < N; ++k) A[r * N + k] -= f * A[col * N + k];
                b[r] -= f * b[col];
            }
        }
        std::vector<double> x(N, 0.0);
        for (size_t r = N; r-- > 0;) {
            double s = b[r];
            for (size_t k = r + 1; k < N; ++k) s -= A[r * N + k] * x[k];
            x[r] = s / A[r * N + r];
        }
        w.assign(x.begin(), x.begin() + long(n));
        for (size_t k = 0; k < 3; ++k) a[k] = x[n + k];
        return true;
    }
};

// A face of `s` trimmed by a loop of 2d curves (anticlockwise, each ending where the next starts), each edge fitted on
// the surface; `edges` gets the edges' curves in the loop's order.
std::unique_ptr<ON_Brep> trimmedByLoop(const ON_NurbsSurface& s, const std::vector<ON_NurbsCurve>& loop, double tol, std::vector<ON_NurbsCurve>* edges = nullptr)
{
    auto b = std::make_unique<ON_Brep>();
    const int si = b->AddSurface(new ON_NurbsSurface(s));
    const int fi = b->NewFace(si).m_face_index;
    const int li = b->NewLoop(ON_BrepLoop::outer, b->m_F[fi]).m_loop_index;
    const size_t n = loop.size();
    std::vector<int> vi;
    for (const auto& c : loop) {
        const ON_3dPoint uv = c.PointAtStart();
        vi.push_back(b->NewVertex(s.PointAt(uv.x, uv.y), tol).m_vertex_index);
    }
    if (edges) edges->clear();
    for (size_t k = 0; k < n; ++k) {
        const ON_NurbsCurve* c2 = &loop[k];
        const ON_Interval d = c2->Domain();
        // The edge: a cubic through the surface's points along the trim (more points until it keeps within the
        // tolerance between them; CrvOnSrf's fit to a model tolerance on a 40 m arch took seconds an edge).
        std::unique_ptr<ON_NurbsCurve> e3;
        double dev = 0;
        for (int np : {33, 65, 129, 257}) {
            std::vector<ON_3dPoint> pts;
            std::vector<double> prm;
            for (int i = 0; i < np; ++i) {
                const ON_3dPoint uv = c2->PointAt(d.ParameterAt(double(i) / (np - 1)));
                pts.push_back(s.PointAt(uv.x, uv.y)), prm.push_back(double(i) / (np - 1));
            }
            e3 = interpolateCubic(pts, prm);
            if (!e3) return nullptr;
            dev = 0;
            for (int i = 0; i + 1 < np; ++i) {
                const ON_3dPoint uv = c2->PointAt(d.ParameterAt((i + 0.5) / (np - 1)));
                dev = std::max(dev, e3->PointAt(e3->Domain().ParameterAt((i + 0.5) / (np - 1))).DistanceTo(s.PointAt(uv.x, uv.y)));
            }
            if (dev <= tol) break;
        }
        if (edges) edges->push_back(*e3);
        const int c3i = b->AddEdgeCurve(e3.release());
        const int ei = b->NewEdge(b->m_V[vi[k]], b->m_V[vi[(k + 1) % n]], c3i).m_edge_index;
        b->m_E[ei].m_tolerance = std::max(tol, dev);
        auto* t2 = new ON_NurbsCurve(*c2);
        t2->ChangeDimension(2);
        const int c2i = b->AddTrimCurve(t2);
        ON_BrepTrim& t = b->NewTrim(b->m_E[ei], false, b->m_L[li], c2i);
        t.m_type = ON_BrepTrim::boundary;
        t.m_tolerance[0] = t.m_tolerance[1] = 0;
    }
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags(false);
    b->SetTrimBoundingBoxes(true);
    return b->IsValid() ? std::move(b) : nullptr;
}

}  // namespace

ShellRoofResult shellRoof(const std::vector<ON_3dPoint>& supportsIn, const ShellRoofOptions& o, double tol)
{
    ShellRoofResult r;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<ON_3dPoint> S = supportsIn;
    r.supports = int(S.size());
    if (S.size() < 3) {
        r.error = "ShellRoof needs three or more support points.";
        return r;
    }
    if (!(o.height > 0)) {
        r.error = "ShellRoof needs a height (Height=).";
        return r;
    }
    // Round their middle in plan (anticlockwise).
    ON_3dPoint c(0, 0, 0);
    for (const auto& p : S) c += p;
    c /= double(S.size());
    std::sort(S.begin(), S.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) { return std::atan2(a.y - c.y, a.x - c.x) < std::atan2(b.y - c.y, b.x - c.x); });
    const size_t n = S.size();
    double meanZ = 0, perim = 0;
    for (size_t i = 0; i < n; ++i) meanZ += S[i].z / double(n), perim += ON_2dVector(S[(i + 1) % n].x - S[i].x, S[(i + 1) % n].y - S[i].y).Length();
    if (!(perim > 0)) {
        r.error = "The supports lie on one point in plan.";
        return r;
    }
    // The free edges: an arc in plan bowing in between two supports, rising as an arch.
    const double rise = std::clamp(o.edgeRise, 0.0, 0.95) * o.height;
    const double A = 1.8, coshA = std::cosh(A);
    auto arch = [&](double t) { return (coshA - std::cosh(A * (2 * t - 1))) / (coshA - 1); };
    std::vector<ON_Arc> arcs(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint a(S[i].x, S[i].y, 0), b(S[(i + 1) % n].x, S[(i + 1) % n].y, 0);
        const ON_3dVector d = b - a;
        const double len = d.Length();
        ON_3dVector in(-d.y, d.x, 0);
        in.Unitize();
        if (!(len > 0) || !arcs[i].Create(a, 0.5 * (a + b) + 0.09 * len * in, b)) {
            r.error = "Two supports lie on one point in plan.";
            return r;
        }
    }
    auto planAt = [&](size_t i, double t) {
        const ON_3dPoint p = arcs[i].PointAt(arcs[i].Domain().ParameterAt(t));
        return ON_2dPoint(p.x, p.y);
    };
    auto heightAt = [&](size_t i, double t) { return S[i].z + t * (S[(i + 1) % n].z - S[i].z) + rise * arch(t); };
    // The outline, dense, with its heights.
    std::vector<ON_2dPoint> poly;
    std::vector<double> polyZ;
    const int dense = 48;
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < dense; ++k) poly.push_back(planAt(i, double(k) / dense)), polyZ.push_back(heightAt(i, double(k) / dense));
    ON_BoundingBox pb;
    for (const auto& p : poly) pb.Set(ON_3dPoint(p.x, p.y, 0), true);
    const double span = std::max(pb.m_max.x - pb.m_min.x, pb.m_max.y - pb.m_min.y);
    auto inside = [&](double x, double y) {
        bool in = false;
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if ((poly[i].y > y) != (poly[j].y > y) && x < (poly[j].x - poly[i].x) * (y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) in = !in;
        return in;
    };
    auto distance = [&](double x, double y, double* zNear = nullptr) {
        double best = 1e300;
        for (size_t i = 0; i < poly.size(); ++i) {
            const ON_2dPoint &p = poly[i], &q = poly[(i + 1) % poly.size()];
            const ON_2dVector d = q - p;
            const double l2 = d * d;
            const double t = l2 > 0 ? std::clamp(((ON_2dPoint(x, y) - p) * d) / l2, 0.0, 1.0) : 0;
            const double dd = (ON_2dPoint(x, y) - (p + t * d)).Length();
            if (dd < best) {
                best = dd;
                if (zNear) *zNear = polyZ[i] + t * (polyZ[(i + 1) % poly.size()] - polyZ[i]);
            }
        }
        return best;
    };
    // The inside first, on a fine plan grid: a membrane on the arches (Laplace) plus an inflated cushion (Poisson),
    // scaled so its top is at the height.
    const double h = span / 64;
    const int nx = std::max(8, int(std::ceil((pb.m_max.x - pb.m_min.x) / h)) + 3), ny = std::max(8, int(std::ceil((pb.m_max.y - pb.m_min.y) / h)) + 3);
    const double gx0 = pb.m_min.x - h, gy0 = pb.m_min.y - h;
    std::vector<double> base(size_t(nx * ny), 0.0), bump(size_t(nx * ny), 0.0), dist(size_t(nx * ny), 0.0);
    std::vector<char> in(size_t(nx * ny), 0);
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const double x = gx0 + i * h, y = gy0 + j * h;
            const size_t k = size_t(i * ny + j);
            double zn = meanZ;
            dist[k] = distance(x, y, &zn);
            in[k] = inside(x, y) && i > 0 && j > 0 && i < nx - 1 && j < ny - 1;
            base[k] = in[k] ? meanZ + 0.5 * rise : zn;
        }
    for (int it = 0; it < 900; ++it)
        for (int i = 1; i < nx - 1; ++i)
            for (int j = 1; j < ny - 1; ++j) {
                const size_t k = size_t(i * ny + j);
                if (!in[k]) continue;
                const size_t l = k - size_t(ny), rt = k + size_t(ny), dn = k - 1, up1 = k + 1;
                base[k] += 1.8 * (0.25 * (base[l] + base[rt] + base[dn] + base[up1]) - base[k]);
                bump[k] += 1.8 * (0.25 * (bump[l] + bump[rt] + bump[dn] + bump[up1] + 1.0) - bump[k]);
            }
    double bumpTop = 0, baseAtTop = meanZ;
    for (size_t k = 0; k < bump.size(); ++k)
        if (bump[k] > bumpTop) bumpTop = bump[k], baseAtTop = base[k];
    const double kk = bumpTop > 0 ? std::max(0.0, (meanZ + o.height - baseAtTop) / bumpTop) : 0;
    // The spline: through the arches, near the cushion inside (a little smoothing there).
    std::vector<ON_3dPoint> pts;
    std::vector<double> lambda;
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 20; ++k) {
            const double t = k / 20.0;
            const ON_2dPoint p = planAt(i, t);
            pts.push_back(ON_3dPoint(p.x, p.y, heightAt(i, t))), lambda.push_back(0);
        }
    for (int i = 1; i < nx - 1; i += 3)
        for (int j = 1; j < ny - 1; j += 3) {
            const size_t k = size_t(i * ny + j);
            if (!in[k] || dist[k] < 1.6 * h) continue;
            pts.push_back(ON_3dPoint(gx0 + i * h, gy0 + j * h, base[k] + kk * bump[k])), lambda.push_back(1e-4);
        }
    PlanSpline spl;
    spl.o = ON_2dPoint(0.5 * (pb.m_min.x + pb.m_max.x), 0.5 * (pb.m_min.y + pb.m_max.y));
    spl.L = span;
    if (!spl.fit(pts, lambda)) {
        r.error = "The roof's surface could not be fitted.";
        return r;
    }
    // The surface: the spline on a plan grid over the outline's box (a little past it), cubic through the grid. Its
    // (u, v) is the plan itself scaled, so the arcs map into it as they are.
    const double pad = 0.04 * span;
    const double X0 = pb.m_min.x - pad, Y0 = pb.m_min.y - pad, W = pb.m_max.x - pb.m_min.x + 2 * pad, D = pb.m_max.y - pb.m_min.y + 2 * pad;
    const int Gl = 34;
    const int Gu = W >= D ? Gl : std::max(10, int(std::lround(Gl * W / D))), Gv = D >= W ? Gl : std::max(10, int(std::lround(Gl * D / W)));
    std::vector<std::vector<ON_3dPoint>> g(static_cast<size_t>(Gu), std::vector<ON_3dPoint>(static_cast<size_t>(Gv)));
    std::vector<std::vector<double>> gd(static_cast<size_t>(Gu), std::vector<double>(static_cast<size_t>(Gv), 0.0));  // how far inside the outline (0 outside)
    for (int i = 0; i < Gu; ++i)
        for (int j = 0; j < Gv; ++j) {
            const double x = X0 + W * i / (Gu - 1), y = Y0 + D * j / (Gv - 1);
            g[size_t(i)][size_t(j)] = ON_3dPoint(x, y, spl.at(x, y));
            gd[size_t(i)][size_t(j)] = inside(x, y) ? distance(x, y) : 0;
        }
    auto design = surfaceThroughGrid(g);
    if (!design) {
        r.error = "The roof's surface could not be fitted.";
        return r;
    }
    const ON_Interval du = design->Domain(0), dv = design->Domain(1);
    std::vector<ON_NurbsCurve> loop(n);
    for (size_t i = 0; i < n; ++i) {
        ON_ArcCurve ac(arcs[i]);
        ON_NurbsCurve nc;
        if (!ac.GetNurbForm(nc)) {
            r.error = "An edge's arc could not be made.";
            return r;
        }
        nc.Transform(ON_Xform::TranslationTransformation(-X0, -Y0, 0));
        nc.Transform(ON_Xform::DiagonalTransformation(du.Length() / W, dv.Length() / D, 1));
        nc.Transform(ON_Xform::TranslationTransformation(du.Min(), dv.Min(), 0));
        loop[i] = nc;
    }
    auto designBrep = trimmedByLoop(*design, loop, tol);
    if (!designBrep) {
        r.error = "The roof's surface could not be trimmed by its edges.";
        return r;
    }
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const auto t1 = std::chrono::steady_clock::now();
    // Toward the compression-only form: the inside moved, the edges kept (the nudge fades in over a band inside them).
    const double nudge = std::clamp(o.nudge, 0.0, 1.0);
    r.nudge = nudge;
    const Reading before = readFunicular(*designBrep, S, o);
    if (!before.ok) {
        r.error = before.needSupports ? "Nothing touches the ground: give the supports (points)." : "The compression-only form could not be found: " + before.error;
        return r;
    }
    r.p90Before = before.p90, r.maxBefore = before.max, r.readingBefore = before.level;
    std::unique_ptr<ON_NurbsSurface> mid = std::move(design);
    std::unique_ptr<ON_Brep> surface = std::move(designBrep);
    if (nudge > 0) {
        const TriangleTree tree(trianglesOfMeshes({&before.found}));
        const ON_BoundingBox box = tree.box();
        const double lift = box.Diagonal().Length() + 1;
        const double band = 0.14 * span;
        std::vector<std::vector<double>> dz(static_cast<size_t>(Gu), std::vector<double>(static_cast<size_t>(Gv), 0.0));
        std::vector<std::vector<char>> got(static_cast<size_t>(Gu), std::vector<char>(static_cast<size_t>(Gv), 0));
        for (int i = 0; i < Gu; ++i)
            for (int j = 0; j < Gv; ++j) {
                if (!(gd[size_t(i)][size_t(j)] > 0)) continue;
                const ON_3dPoint& p = g[size_t(i)][size_t(j)];
                double t = 0;
                if (!tree.ray(ON_3dPoint(p.x, p.y, box.m_max.z + lift), -up(), t)) continue;
                dz[size_t(i)][size_t(j)] = nudge * (box.m_max.z + lift - t - p.z);
                got[size_t(i)][size_t(j)] = 1;
            }
        // Outside the outline the change carried on from the inside (so the edges move with it), then all smoothed a
        // few rounds (read point by point it rippled).
        for (int round = 0; round < 40; ++round) {
            auto next = dz;
            for (int i = 0; i < Gu; ++i)
                for (int j = 0; j < Gv; ++j) {
                    if (got[size_t(i)][size_t(j)]) continue;
                    double s = 0;
                    int c = 0;
                    for (const auto& [di, dj] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
                        const int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= Gu || b >= Gv) continue;
                        s += dz[size_t(a)][size_t(b)], ++c;
                    }
                    if (c) next[size_t(i)][size_t(j)] = s / c;
                }
            dz.swap(next);
        }
        for (int round = 0; round < 10; ++round) {
            auto next = dz;
            for (int i = 1; i + 1 < Gu; ++i)
                for (int j = 1; j + 1 < Gv; ++j)
                    next[size_t(i)][size_t(j)] = 0.5 * dz[size_t(i)][size_t(j)] +
                                                 0.125 * (dz[size_t(i - 1)][size_t(j)] + dz[size_t(i + 1)][size_t(j)] + dz[size_t(i)][size_t(j - 1)] + dz[size_t(i)][size_t(j + 1)]);
            dz.swap(next);
        }
        // The edges move half as far as the inside (they stay arches, a little nearer the found form), the supports
        // not at all.
        auto ng = g;
        for (int i = 0; i < Gu; ++i)
            for (int j = 0; j < Gv; ++j) {
                const double s = std::min(1.0, gd[size_t(i)][size_t(j)] / band);
                double nearSupport = 1e300;
                for (const auto& q : S) nearSupport = std::min(nearSupport, ON_2dVector(g[size_t(i)][size_t(j)].x - q.x, g[size_t(i)][size_t(j)].y - q.y).Length());
                const double hold = std::min(1.0, nearSupport / (0.08 * span));
                ng[size_t(i)][size_t(j)].z += dz[size_t(i)][size_t(j)] * (0.5 + 0.5 * s * s * (3 - 2 * s)) * hold * hold * (3 - 2 * hold);
            }
        auto s2 = surfaceThroughGrid(ng);
        auto b2 = s2 ? trimmedByLoop(*s2, loop, tol) : nullptr;
        const Reading after = b2 ? readFunicular(*b2, S, o) : Reading{};
        if (b2 && after.ok && after.p90 < before.p90) {
            g = std::move(ng);
            mid = std::move(s2);
            surface = std::move(b2);
            r.p90After = after.p90, r.maxAfter = after.max, r.readingAfter = after.level;
        } else {
            // Nudging did not bring it nearer (its arched edges already carry it): the design kept.
            r.notes.push_back("the nudge did not bring it nearer the compression-only form: the design is kept");
            r.p90After = r.p90Before, r.maxAfter = r.maxBefore, r.readingAfter = r.readingBefore;
        }
    } else {
        r.p90After = r.p90Before, r.maxAfter = r.maxBefore, r.readingAfter = r.readingBefore;
    }
    r.surface = std::unique_ptr<ON_Brep>(surface->Duplicate());
    if (o.thickness > 0) {
        // Thickened as height fields over the same plan (so the two faces trim by the same arcs): half the thickness
        // above and below along the slope's normal (vertically at most three times as much where it is steep); the
        // sides ruled between the two faces' edges, each support a short upright edge.
        std::vector<std::vector<ON_3dPoint>> top = g, bottom = g;
        for (int i = 0; i < Gu; ++i)
            for (int j = 0; j < Gv; ++j) {
                ON_3dPoint p;
                ON_3dVector su, sv;
                mid->Ev1Der(du.ParameterAt(double(i) / (Gu - 1)), dv.ParameterAt(double(j) / (Gv - 1)), p, su, sv);
                const double zx = std::fabs(su.x) > 1e-12 ? su.z / su.x : 0, zy = std::fabs(sv.y) > 1e-12 ? sv.z / sv.y : 0;
                const double k = 0.5 * o.thickness * std::min(3.0, std::sqrt(1 + zx * zx + zy * zy));
                top[size_t(i)][size_t(j)].z += k, bottom[size_t(i)][size_t(j)].z -= k;
            }
        std::unique_ptr<ON_Brep> solid;
        auto st = surfaceThroughGrid(top), sb = surfaceThroughGrid(bottom);
        std::vector<ON_NurbsCurve> et, eb;
        auto ft = st ? trimmedByLoop(*st, loop, tol, &et) : nullptr;
        auto fb = sb ? trimmedByLoop(*sb, loop, tol, &eb) : nullptr;
        if (ft && fb && et.size() == n && eb.size() == n) {
            std::vector<std::unique_ptr<ON_Brep>> faces;
            faces.push_back(std::move(ft));
            faces.push_back(std::move(fb));
            for (size_t i = 0; i < n; ++i) {
                auto rs = std::make_unique<ON_NurbsSurface>();
                if (rs->CreateRuledSurface(et[i], eb[i])) faces.push_back(brepOfSurface(rs.release()));
            }
            std::vector<const ON_Brep*> ptrs;
            for (const auto& f : faces)
                if (f) ptrs.push_back(f.get());
            JoinBrepsResult j = joinBreps(ptrs, std::max(tol, o.thickness * 1e-3));
            if (ptrs.size() == n + 2 && j.breps.size() == 1 && j.breps.front()) {
                if (!j.breps.front()->IsSolid()) finishSolid(*j.breps.front());
                if (j.breps.front()->IsSolid()) solid = std::move(j.breps.front());
            }
        }
        if (!solid) r.notes.push_back("not thickened (its faces did not close up): the surface is given");
        r.brep = solid ? std::move(solid) : std::move(surface);
    } else {
        r.brep = std::move(surface);
    }
    QualityOptions q = o.quality;
    q.singleFace = true;
    if (o.checkQuality) r.quality = checkQuality(*r.surface, q, tol);
    if (o.checkQuality && o.thickness > 0 && r.brep->m_F.Count() > 1) {
        QualityOptions qs = q;
        qs.singleFace = false;
        const Quality solid = checkQuality(*r.brep, qs, tol);
        if (solid.selfIntersects) r.quality.problems.push_back("the thickened shell crosses itself near the tightest bend (thinner, or a larger radius)");
    }
    r.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    return r;
}

ShellRoofResult shellRoofFrom(const ON_Brep& form, const std::vector<ON_3dPoint>& supports, const ShellRoofOptions& o, double tol)
{
    ShellRoofResult r;
    r.supports = int(supports.size());
    if (form.m_F.Count() != 1 || !form.m_F[0].SurfaceOf()) {
        r.error = "ShellRoof nudges a single surface (one face).";
        return r;
    }
    const ON_Surface* srf = form.m_F[0].SurfaceOf();
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    const int M = 33;
    std::vector<std::vector<ON_3dPoint>> g(static_cast<size_t>(M), std::vector<ON_3dPoint>(static_cast<size_t>(M)));
    for (int i = 0; i < M; ++i)
        for (int j = 0; j < M; ++j) g[size_t(i)][size_t(j)] = srf->PointAt(du.ParameterAt(double(i) / (M - 1)), dv.ParameterAt(double(j) / (M - 1)));
    finishRoof(r, g, supports, o, tol, form);
    if (form.m_F[0].m_li.Count() > 1 || !form.FaceIsSurface(0)) r.notes.push_back("the form's trims were not carried over: the whole surface was nudged");
    return r;
}

// ------------------------------------------------------------------------------------------------- FlowBlob
BlobResult flowBlob(const std::vector<Block>& blocks, const BlobOptions& o, double tol)
{
    BlobResult r;
    if (blocks.empty()) {
        r.error = "FlowBlob needs one or more blocks.";
        return r;
    }
    ON_BoundingBox all;
    double smallest = 1e300;
    for (const Block& b : blocks) {
        all.Union(b.box);
        const ON_3dVector d = b.box.Diagonal();
        smallest = std::min({smallest, d.x, d.y, d.z});
    }
    std::string why;
    // Fitting to the size needs a point inside each block side (one segment: the eight corners only, and the fitted
    // surface between them bulges and is pulled back in): two at least then.
    const int segments = std::clamp(o.segments, o.fitSize ? 2 : 1, 8);
    r.segments = segments;
    SubDNet net = blocksNet(blocks, segments, &why);
    if (net.faces.empty()) {
        r.error = why.empty() ? "The blocks do not make one closed piece." : why;
        return r;
    }
    const double size = all.Diagonal().Length();
    auto measure = [&](const SubDNet& n, double& shrink, double& bulge, double share[3]) {
        auto s = subdOfNet(n);
        if (!s) return false;
        const ON_Mesh m = subdSurfaceMesh(*s, 2);
        ON_BoundingBox mb;
        bulge = 0;
        for (int i = 0; i < m.VertexCount(); ++i) {
            const ON_3dPoint p(m.m_V[i]);
            mb.Set(p, true);
            bulge = std::max(bulge, blocksDistance(blocks, p));
        }
        shrink = 0;
        for (int a = 0; a < 3; ++a) {
            share[a] = all.Diagonal()[a] > 0 ? mb.Diagonal()[a] / all.Diagonal()[a] : 1;
            shrink = std::max(shrink, 1 - share[a]);
        }
        return true;
    };
    double dummy[3];
    if (!measure(net, r.shrinkBefore, r.bulgeBefore, dummy)) {
        r.error = "The blocks' cage could not be made a SubD.";
        return r;
    }
    if (o.fitSize) {
        // Targets for the limit points: each cage point projected onto its own block rounded at its convex edges by R
        // (the union of rounded blocks: the blocks' outside with convex edges rounded). A point at a junction (whose
        // rounded target falls inside another block) stays where it is, on the union's boundary: the concave corner is
        // rounded by the smooth surface itself, a fillet, and what bulges past the blocks is pulled back below.
        // Each block's rounding: 18 % of its least side (a fit that would fold over is taken back below).
        auto radiusOf = [&](const Block& b) {
            const ON_3dVector d = b.box.Diagonal();
            // Card 59D: Softness 0..1 sets it from 8 % to half the least side (a pebble); unset 18 %.
            const double share = o.softness >= 0 ? 0.08 + 0.42 * std::clamp(o.softness, 0.0, 1.0) : 0.18;
            return std::max(tol, share * std::min({d.x, d.y, d.z}));
        };
        auto rounded = [&](const Block& b, const ON_3dPoint& p) {
            const double R = radiusOf(b);
            if (b.cylinder) {
                const int ax = b.axis;
                const double lo = b.box.m_min[ax], hi = b.box.m_max[ax];
                const double mid = 0.5 * (lo + hi), H = 0.5 * (hi - lo);
                double rho2 = 0;
                for (int a = 0; a < 3; ++a)
                    if (a != ax) rho2 += (p[a] - b.centre[a]) * (p[a] - b.centre[a]);
                const double dx = std::sqrt(rho2) - (b.radius - R), dy = std::fabs(p[ax] - mid) - (H - R);
                return std::min(std::max(dx, dy), 0.0) + std::hypot(std::max(dx, 0.0), std::max(dy, 0.0)) - R;
            }
            const ON_3dPoint c = b.box.Center();
            const ON_3dVector h = 0.5 * b.box.Diagonal();
            double q[3], out2 = 0, inMax = -1e300;
            for (int a = 0; a < 3; ++a) {
                q[a] = std::fabs(p[a] - c[a]) - (h[a] - R);
                out2 += std::max(q[a], 0.0) * std::max(q[a], 0.0);
                inMax = std::max(inMax, q[a]);
            }
            return std::sqrt(out2) + std::min(inMax, 0.0) - R;
        };
        std::vector<ON_3dPoint> target(net.pts.size());
        // A junction point's target: half way from its cage point to where the plain cage's smooth surface has it (the
        // plain fillet halved: soft, and only half as far past the blocks).
        const auto plainSubD = subdOfNet(net);
        const LimitPoints plainLimit = plainSubD ? limitPoints(*plainSubD) : LimitPoints{};
        for (size_t k = 0; k < net.pts.size(); ++k) {
            const ON_3dPoint p = net.pts[k];
            size_t own = 0;
            double ownD = 1e300;
            for (size_t i = 0; i < blocks.size(); ++i) {
                // Its block: the one whose (sharp) boundary it lies on.
                const double d = std::fabs(rounded(blocks[i], p) + 0.0) - 0.0;
                double sharp = 0;
                {
                    const Block& b = blocks[i];
                    if (b.cylinder) sharp = d;
                    else {
                        const ON_3dPoint c = b.box.Center();
                        const ON_3dVector h = 0.5 * b.box.Diagonal();
                        double m = -1e300, o2 = 0;
                        for (int a = 0; a < 3; ++a) {
                            const double qa = std::fabs(p[a] - c[a]) - h[a];
                            m = std::max(m, qa);
                            o2 += std::max(qa, 0.0) * std::max(qa, 0.0);
                        }
                        sharp = std::fabs(std::sqrt(o2) + std::min(m, 0.0));
                    }
                }
                if (sharp < ownD) ownD = sharp, own = i;
            }
            ON_3dPoint x = p;
            const double e = 1e-4 * size;
            for (int it = 0; it < 12; ++it) {
                const double d = rounded(blocks[own], x);
                if (std::fabs(d) < 1e-7 * size) break;
                ON_3dVector gdir(rounded(blocks[own], x + ON_3dVector(e, 0, 0)) - rounded(blocks[own], x - ON_3dVector(e, 0, 0)),
                                 rounded(blocks[own], x + ON_3dVector(0, e, 0)) - rounded(blocks[own], x - ON_3dVector(0, e, 0)),
                                 rounded(blocks[own], x + ON_3dVector(0, 0, e)) - rounded(blocks[own], x - ON_3dVector(0, 0, e)));
                if (!gdir.Unitize()) break;
                x = x - d * gdir;
            }
            const bool junction = blocksDistance(blocks, x) < -1e-3 * size;
            target[k] = !junction ? x : plainLimit.p.size() == net.pts.size() ? 0.5 * (p + plainLimit.p[k]) : p;
            // Where the plain smooth surface is already there (a wall's middle rows), it is left as it is: pinning every
            // point to the wall at uneven row spacing rippled the wall into a groove.
            if (plainLimit.p.size() == net.pts.size()) {
                const ON_3dVector d = blocks[own].box.Diagonal();
                if (target[k].DistanceTo(plainLimit.p[k]) < 0.03 * std::min({d.x, d.y, d.z})) target[k] = plainLimit.p[k];
                // Card 59D: a soft blob (Softness over 0.6) is let go toward the plain cage's own smooth surface (rounder
                // and a little smaller), all of the way at 1: a pebble, not a rounded box.
                if (o.softness > 0.6) target[k] = target[k] + (std::min(1.0, (o.softness - 0.6) / 0.4) * 0.85) * (plainLimit.p[k] - target[k]);
            }
        }
        SubDNet fitted = net;
        fitLimitPoints(fitted, target, std::vector<char>(net.pts.size(), 1), 80, 1e-6 * size);
        double shrink = 0, bulge = 0, share[3] = {1, 1, 1};
        if (measure(fitted, shrink, bulge, share)) {
            // What still lies past the blocks (between the fitted points) pulled back in by 37E's fit (kept inside).
            if (bulge > 0.004 * size) {
                SubDNet held = fitted;
                const BlocksFit f = fitNetToBlocks(held, blocks, false, &why);
                double s2 = 0, b2 = 0, sh2[3];
                if (measure(held, s2, b2, sh2) && b2 < bulge) fitted = held, shrink = s2, bulge = b2, std::copy(sh2, sh2 + 3, share), r.rounds += f.rounds;
            }
            // The guard first: a fit that folds the surface over itself, or bends it tighter than half the plain cage's
            // tightest bend (fitting limit points between few cage points rings: a groove along a wall), is taken back
            // toward the plain cage a quarter at a time until it does not. Nothing of it kept: the plain cage.
            const SubDNet plain = net;
            QualityOptions qo = o.quality;
            double plainRadius = 0;
            if (auto sd = subdOfNet(plain)) {
                const Quality q0 = checkQuality(*sd, qo, tol);
                plainRadius = q0.flat ? 0 : q0.minRadius;
            }
            r.fitShare = 0;
            for (double t : {1.0, 0.75, 0.5, 0.25}) {
                SubDNet trial = fitted;
                for (size_t k = 0; k < trial.pts.size(); ++k) trial.pts[k] = plain.pts[k] + t * (fitted.pts[k] - plain.pts[k]);
                auto sd = subdOfNet(trial);
                if (!sd) continue;
                const Quality q = checkQuality(*sd, qo, tol);
                if (q.selfIntersects || (!q.flat && q.minRadius < 0.5 * plainRadius)) continue;
                net = trial;
                r.fitShare = t;
                break;
            }
            if (r.fitShare == 0) net = plain;
            if (r.fitShare < 1) measure(net, shrink, bulge, share);
            r.shrinkAfter = shrink, r.bulgeAfter = bulge;
            std::copy(share, share + 3, r.sizeShare);
            r.rounds += 1;
        }
    } else {
        r.shrinkAfter = r.shrinkBefore, r.bulgeAfter = r.bulgeBefore;
        double sh[3];
        double s1 = 0, b1 = 0;
        if (measure(net, s1, b1, sh)) std::copy(sh, sh + 3, r.sizeShare);
    }
    // Card 59D: Softness over a half also smooths the cage itself, then stretches it back to the box it had: a pebble at
    // the blocks' size, not a rounded box. Card 59D2 (the user: "the skin's big form is a bit ugly": uneven bulges, a
    // pinch in the middle, a lumpy outline): the smoothing does not shrink (a step in, a step back out, rounds by the
    // softness), the foot stays flat, and the cage is then drawn toward a full dome over the same box (a superellipse
    // in every section) as far as it takes for the mass to have no dent or pinch (the fairness guard), so the form is
    // full and calm with the blocks' proportions.
    if (o.softness > 0.5 && !net.faces.empty()) {
        const int rounds = int(std::lround((std::min(o.softness, 1.0) - 0.5) * 24));
        std::vector<std::set<int>> nb(net.pts.size());
        for (const auto& f : net.faces)
            for (size_t i = 0; i < f.size(); ++i) {
                const int a = f[i], b = f[(i + 1) % f.size()];
                nb[size_t(a)].insert(b), nb[size_t(b)].insert(a);
            }
        ON_BoundingBox before;
        for (const auto& p : net.pts) before.Set(p, true);
        const double footZ = before.m_min.z, footEps = 1e-6 * before.Diagonal().Length() + tol;
        std::vector<char> foot(net.pts.size());
        for (size_t k = 0; k < net.pts.size(); ++k) foot[k] = net.pts[k].z <= footZ + footEps;
        auto step = [&](double f) {
            std::vector<ON_3dPoint> next = net.pts;
            for (size_t k = 0; k < net.pts.size(); ++k) {
                if (nb[k].empty()) continue;
                ON_3dVector mean(0, 0, 0);
                for (int j : nb[k]) mean += ON_3dVector(net.pts[size_t(j)]);
                mean /= double(nb[k].size());
                next[k] = net.pts[k] + f * (ON_3dPoint(mean) - net.pts[k]);
                if (foot[k]) next[k].z = footZ;
            }
            net.pts = next;
        };
        for (int it = 0; it < rounds; ++it) step(0.6), step(-0.63);
        auto stretch = [&](SubDNet& n) {
            ON_BoundingBox after;
            for (const auto& p : n.pts) after.Set(p, true);
            for (auto& p : n.pts)
                for (int a = 0; a < 3; ++a) {
                    const double span = after.m_max[a] - after.m_min[a];
                    if (span > 0) p[a] = before.m_min[a] + (p[a] - after.m_min[a]) * (before.m_max[a] - before.m_min[a]) / span;
                }
        };
        stretch(net);
        // The full dome over the box: centred on the foot, a superellipse (exponent 2.6) every way.
        const ON_3dPoint c(0.5 * (before.m_min.x + before.m_max.x), 0.5 * (before.m_min.y + before.m_max.y), footZ);
        const double ax = 0.5 * (before.m_max.x - before.m_min.x), ay = 0.5 * (before.m_max.y - before.m_min.y), az = before.m_max.z - footZ;
        const double e = 2.6;
        std::vector<ON_3dPoint> dome(net.pts.size());
        for (size_t k = 0; k < net.pts.size(); ++k) {
            const ON_3dPoint& p = net.pts[k];
            const double qx = ax > 0 ? (p.x - c.x) / ax : 0, qy = ay > 0 ? (p.y - c.y) / ay : 0, qz = az > 0 ? std::max(0.0, (p.z - c.z) / az) : 0;
            const double r = std::pow(std::pow(std::fabs(qx), e) + std::pow(std::fabs(qy), e) + std::pow(std::fabs(qz), e), 1 / e);
            const double s = r > 1e-9 ? 1 / r : 0;
            dome[k] = ON_3dPoint(c.x + ax * qx * s, c.y + ay * qy * s, foot[k] ? footZ : c.z + az * qz * s);
        }
        // The foot: its rim goes to the dome's rim; the points inside it are scaled with the rim (pushed out to the
        // rim themselves they folded the foot over).
        {
            double ratio = 0;
            int rim = 0;
            std::vector<char> onRim(net.pts.size(), 0);
            for (size_t k = 0; k < net.pts.size(); ++k)
                if (foot[k])
                    for (int j : nb[k])
                        if (!foot[size_t(j)]) onRim[k] = 1;
            for (size_t k = 0; k < net.pts.size(); ++k)
                if (onRim[k]) {
                    const double d0 = ON_2dVector(net.pts[k].x - c.x, net.pts[k].y - c.y).Length(), d1 = ON_2dVector(dome[k].x - c.x, dome[k].y - c.y).Length();
                    if (d0 > 1e-9) ratio += d1 / d0, ++rim;
                }
            ratio = rim ? ratio / rim : 1;
            for (size_t k = 0; k < net.pts.size(); ++k)
                if (foot[k] && !onRim[k]) dome[k] = ON_3dPoint(c.x + (net.pts[k].x - c.x) * ratio, c.y + (net.pts[k].y - c.y) * ratio, footZ);
        }
        QualityOptions qf = o.quality;
        qf.fairness = true;
        qf.samples = std::min(qf.samples > 0 ? qf.samples : 12, 12);
        // The foot's rim a crease: the mass stands on a flat floor with a clean outline (its smooth limit pulled the
        // ground line into lumps where the blocks had met).
        for (size_t k = 0; k < net.pts.size(); ++k)
            if (foot[k])
                for (int j : nb[k]) {
                    bool rimK = false, rimJ = false;
                    for (int a : nb[k]) rimK = rimK || !foot[size_t(a)];
                    if (!foot[size_t(j)]) continue;
                    for (int a : nb[size_t(j)]) rimJ = rimJ || !foot[size_t(a)];
                    if (rimK && rimJ) net.creases.insert(SubDNet::key(int(k), j));
                }
        const SubDNet smoothed = net;
        for (double t : {0.0, 0.3, 0.55, 0.8, 1.0}) {
            SubDNet trial = smoothed;
            for (size_t k = 0; k < trial.pts.size(); ++k) trial.pts[k] = smoothed.pts[k] + t * (dome[k] - smoothed.pts[k]);
            if (t >= 1) {
                // On the dome itself the cage's points still lie unevenly (bunched where two blocks met, which dents the
                // smooth surface between them): spread along the dome (a smoothing step, then each point back onto it).
                net = trial;
                for (int it = 0; it < 12; ++it) {
                    step(0.5);
                    for (size_t k = 0; k < net.pts.size(); ++k) {
                        // The foot's inside stays where the step left it; its rim goes back onto the dome's rim.
                        bool rim = false;
                        if (foot[k])
                            for (int j : nb[k]) rim = rim || !foot[size_t(j)];
                        if (foot[k] && !rim) continue;
                        ON_3dPoint& q = net.pts[k];
                        const double qx = ax > 0 ? (q.x - c.x) / ax : 0, qy = ay > 0 ? (q.y - c.y) / ay : 0, qz = az > 0 ? std::max(0.0, (q.z - c.z) / az) : 0;
                        const double rr = std::pow(std::pow(std::fabs(qx), e) + std::pow(std::fabs(qy), e) + std::pow(std::fabs(qz), e), 1 / e);
                        if (rr > 1e-9) q = ON_3dPoint(c.x + ax * qx / rr, c.y + ay * qy / rr, c.z + az * qz / rr);
                    }
                }
                trial = net;
            }
            stretch(trial);
            net = trial;
            r.fairShare = t;
            auto sd = subdOfNet(trial);
            if (!sd) continue;
            const Quality qq = checkQuality(*sd, qf, tol);
            if (qq.concave <= 0.01 && !qq.selfIntersects) break;
        }
    }
    r.subd = subdOfNet(net, nullptr, &why);
    if (!r.subd) {
        r.error = why.empty() ? "The fitted cage could not be made a SubD." : why;
        return r;
    }
    r.faces = int(net.faces.size()), r.points = int(net.pts.size());
    QualityOptions q = o.quality;
    r.quality = checkQuality(*r.subd, q, tol);
    return r;
}

}  // namespace dn::flow
