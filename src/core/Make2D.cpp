// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Make2D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <unordered_map>

#include "core/Meshing.h"

namespace dn {

Make2DView Make2DView::standard(const std::string& name)
{
    Make2DView v;
    v.name = name;
    const ON_3dVector X = ON_3dVector::XAxis, Y = ON_3dVector::YAxis, Z = ON_3dVector::ZAxis;
    if (name == "Front") v.right = X, v.up = Z, v.forward = Y;
    else if (name == "Back") v.right = -X, v.up = Z, v.forward = -Y;
    else if (name == "Right") v.right = Y, v.up = Z, v.forward = -X;
    else if (name == "Left") v.right = -Y, v.up = Z, v.forward = X;
    else if (name == "Bottom") v.right = X, v.up = -Y, v.forward = Z;
    else v.right = X, v.up = Y, v.forward = -Z;  // Top
    return v;
}

namespace {

// A curve's length, near enough (for sizes and steps).
double lengthOf(const ON_Curve& c)
{
    if (const auto* l = ON_LineCurve::Cast(&c)) return l->m_line.Length();
    const ON_Interval d = c.Domain();
    double len = 0;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 64; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(i / 64.0));
        len += p.DistanceTo(prev);
        prev = p;
    }
    return len;
}

// ---------------------------------------------------------------- the view

struct Projection {
    Make2DView v;
    // Where a point lands in the drawing, and whether it is in front of a perspective eye.
    bool to2d(const ON_3dPoint& p, ON_2dPoint& out) const
    {
        const ON_3dVector q = p - v.eye;
        if (!v.perspective) {
            out = ON_2dPoint(q * v.right, q * v.up);
            return true;
        }
        const double z = q * v.forward;
        if (z <= 1e-12) return false;
        out = ON_2dPoint(v.focal * (q * v.right) / z, v.focal * (q * v.up) / z);
        return true;
    }
    // The transform doing the same to a curve (projective in perspective: a NURBS curve takes it exactly).
    ON_Xform xform() const
    {
        ON_Xform x = ON_Xform::Zero4x4;
        const ON_3dVector e(v.eye.x, v.eye.y, v.eye.z);
        const double f = v.perspective ? v.focal : 1.0;
        for (int c = 0; c < 3; ++c) {
            x[0][c] = f * v.right[c];
            x[1][c] = f * v.up[c];
        }
        x[0][3] = -f * (v.right * e);
        x[1][3] = -f * (v.up * e);
        if (v.perspective) {
            for (int c = 0; c < 3; ++c) x[3][c] = v.forward[c];
            x[3][3] = -(v.forward * e);
        } else {
            x[3][3] = 1;
        }
        return x;
    }
    // From a point towards the viewer: the direction, and how far (ON_DBL_MAX in a parallel view).
    ON_3dVector towardViewer(const ON_3dPoint& p, double& reach) const
    {
        if (!v.perspective) {
            reach = ON_DBL_MAX;
            return -v.forward;
        }
        ON_3dVector d = v.eye - p;
        reach = d.Length();
        d.Unitize();
        return d;
    }
    // Which way the view looks at p (for silhouettes).
    ON_3dVector lookAt(const ON_3dPoint& p) const
    {
        if (!v.perspective) return v.forward;
        ON_3dVector d = p - v.eye;
        d.Unitize();
        return d;
    }
};

// ---------------------------------------------------------------- what hides what

struct Occluders {
    std::vector<std::array<ON_3dPoint, 3>> tris;
    std::vector<ON_2dPoint> lo, hi;  // per triangle: its box in the drawing
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> grid;
    double eps = 1e-3;
    // Make2DOptions::keep and ::covers; each cover as polygons in the drawing, its box there and how far along the view
    // it lies.
    std::vector<ON_PlaneEquation> keep;
    struct Cover {
        std::vector<std::vector<ON_2dPoint>> loops;
        ON_2dPoint lo, hi;
        double depth = 0;
    };
    std::vector<Cover> covers;

    bool kept(const ON_3dPoint& p) const
    {
        for (const ON_PlaneEquation& e : keep)
            if (e.ValueAt(p) > eps) return false;
        return true;
    }

    void addCover(const Projection& pr, const std::vector<std::vector<ON_3dPoint>>& loops)
    {
        Cover c;
        c.lo = ON_2dPoint(ON_DBL_MAX, ON_DBL_MAX), c.hi = ON_2dPoint(-ON_DBL_MAX, -ON_DBL_MAX);
        double depth = 0;
        int n = 0;
        for (const auto& l : loops) {
            std::vector<ON_2dPoint> poly;
            for (const ON_3dPoint& p : l) {
                ON_2dPoint s;
                if (!pr.to2d(p, s)) continue;
                poly.push_back(s);
                c.lo.x = std::min(c.lo.x, s.x), c.lo.y = std::min(c.lo.y, s.y), c.hi.x = std::max(c.hi.x, s.x), c.hi.y = std::max(c.hi.y, s.y);
                depth += (p - pr.v.eye) * pr.v.forward, ++n;
            }
            if (poly.size() > 2) c.loops.push_back(std::move(poly));
        }
        if (c.loops.empty() || n == 0) return;
        c.depth = depth / n;
        covers.push_back(std::move(c));
    }

    // Whether a cover lies between p and the viewer (p behind it, inside its region).
    bool covered(const Projection& pr, const ON_3dPoint& p, const ON_2dPoint& s) const
    {
        const double z = (p - pr.v.eye) * pr.v.forward;
        for (const Cover& c : covers) {
            if (z <= c.depth + eps || s.x < c.lo.x || s.x > c.hi.x || s.y < c.lo.y || s.y > c.hi.y) continue;
            bool in = false;
            for (const auto& l : c.loops)
                for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
                    if ((l[i].y > s.y) != (l[j].y > s.y) && s.x < (l[j].x - l[i].x) * (s.y - l[i].y) / (l[j].y - l[i].y) + l[i].x)
                        in = !in;
            if (in) return true;
        }
        return false;
    }

    void build(const Projection& pr)
    {
        ON_BoundingBox box;
        for (size_t i = 0; i < tris.size(); ++i) {
            ON_2dPoint a, b, c;
            ON_2dPoint l(ON_DBL_MAX, ON_DBL_MAX), h(-ON_DBL_MAX, -ON_DBL_MAX);
            bool ok = true;
            for (const ON_3dPoint& p : tris[i]) {
                ON_2dPoint s;
                if (!pr.to2d(p, s)) {
                    ok = false;
                    break;
                }
                l.x = std::min(l.x, s.x), l.y = std::min(l.y, s.y), h.x = std::max(h.x, s.x), h.y = std::max(h.y, s.y);
            }
            if (!ok) l = ON_2dPoint(ON_DBL_MAX, ON_DBL_MAX), h = ON_2dPoint(-ON_DBL_MAX, -ON_DBL_MAX);
            lo.push_back(l), hi.push_back(h);
            if (ok) box.Set(ON_3dPoint(l.x, l.y, 0), true), box.Set(ON_3dPoint(h.x, h.y, 0), true);
        }
        if (!box.IsValid()) return;
        const double w = std::max(box.m_max.x - box.m_min.x, 1e-9), hgt = std::max(box.m_max.y - box.m_min.y, 1e-9);
        // Card 75C: square cells sized by the drawing's area (a tall tower drawn on a square grid of its height used a
        // few columns, a long cell list a point).
        const double want = std::clamp(2.25 * double(tris.size()), 1.0, 160000.0);
        cell = std::max(std::sqrt(w * hgt / want), std::max(w, hgt) / 1200);
        x0 = box.m_min.x, y0 = box.m_min.y;
        nx = std::clamp(int(std::ceil(w / cell)), 1, 1200), ny = std::clamp(int(std::ceil(hgt / cell)), 1, 1200);
        grid.assign(size_t(nx * ny), {});
        for (size_t i = 0; i < tris.size(); ++i) {
            if (lo[i].x > hi[i].x) continue;
            const int ax = std::clamp(int((lo[i].x - x0) / cell), 0, nx - 1), bx = std::clamp(int((hi[i].x - x0) / cell), 0, nx - 1);
            const int ay = std::clamp(int((lo[i].y - y0) / cell), 0, ny - 1), by = std::clamp(int((hi[i].y - y0) / cell), 0, ny - 1);
            for (int y = ay; y <= by; ++y)
                for (int x = ax; x <= bx; ++x) grid[size_t(y * nx + x)].push_back(int(i));
        }
    }

    // Whether anything lies between p and the viewer (further than eps from p).
    bool hidden(const Projection& pr, const ON_3dPoint& p) const
    {
        ON_2dPoint s;
        if (!pr.to2d(p, s)) return false;
        if (!covers.empty() && covered(pr, p, s)) return true;
        if (grid.empty()) return false;
        const int x = int((s.x - x0) / cell), y = int((s.y - y0) / cell);
        if (x < 0 || y < 0 || x >= nx || y >= ny) return false;
        double reach = 0;
        const ON_3dVector d = pr.towardViewer(p, reach);
        for (int i : grid[size_t(y * nx + x)]) {
            if (s.x < lo[size_t(i)].x || s.x > hi[size_t(i)].x || s.y < lo[size_t(i)].y || s.y > hi[size_t(i)].y) continue;
            // Moller-Trumbore.
            const auto& t = tris[size_t(i)];
            const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0];
            const ON_3dVector pv = ON_CrossProduct(d, e2);
            const double det = e1 * pv;
            if (std::abs(det) < 1e-18) continue;
            const ON_3dVector tv = p - t[0];
            const double u = (tv * pv) / det;
            if (u < -1e-9 || u > 1 + 1e-9) continue;
            const ON_3dVector qv = ON_CrossProduct(tv, e1);
            const double v = (d * qv) / det;
            if (v < -1e-9 || u + v > 1 + 1e-9) continue;
            const double dist = (e2 * qv) / det;
            if (dist > eps && dist < reach - eps) return true;
        }
        return false;
    }
};

// A triangle, cut down to the part every plane keeps (<= 0), as triangles again.
void addKeptTriangle(Occluders& o, const std::array<ON_3dPoint, 3>& t)
{
    if (o.keep.empty()) {
        o.tris.push_back(t);
        return;
    }
    std::vector<ON_3dPoint> poly(t.begin(), t.end());
    for (const ON_PlaneEquation& e : o.keep) {
        std::vector<ON_3dPoint> next;
        for (size_t i = 0; i < poly.size(); ++i) {
            const ON_3dPoint& a = poly[i];
            const ON_3dPoint& b = poly[(i + 1) % poly.size()];
            const double va = e.ValueAt(a), vb = e.ValueAt(b);
            if (va <= 0) next.push_back(a);
            if ((va <= 0) != (vb <= 0)) next.push_back(a + (b - a) * (va / (va - vb)));
        }
        poly = std::move(next);
        if (poly.size() < 3) return;
    }
    for (size_t i = 1; i + 1 < poly.size(); ++i) o.tris.push_back({poly[0], poly[i], poly[i + 1]});
}

void addMesh(Occluders& o, const DisplayMesh& m)
{
    for (const auto& f : m.faces) {
        addKeptTriangle(o, {m.vertices[size_t(f[0])], m.vertices[size_t(f[1])], m.vertices[size_t(f[2])]});
        if (f[2] != f[3]) addKeptTriangle(o, {m.vertices[size_t(f[0])], m.vertices[size_t(f[2])], m.vertices[size_t(f[3])]});
    }
}

// ---------------------------------------------------------------- the lines to draw

// A face's trimming loops in its surface's parameters, as polygons (for "is this place on the face").
std::vector<std::vector<ON_2dPoint>> trimPolygons(const ON_BrepFace& f)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        if (!loop) continue;
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t) continue;
            const ON_Interval d = t->Domain();
            for (int k = 0; k < 24; ++k) {
                const ON_3dPoint q = t->PointAt(d.ParameterAt(k / 24.0));
                poly.push_back(ON_2dPoint(q.x, q.y));
            }
        }
        if (poly.size() >= 3) out.push_back(std::move(poly));
    }
    return out;
}

bool onFace(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_Interval& du, const ON_Interval& dv, double u, double v)
{
    // A place on the surface's own edge (an outline along a closed surface's seam) is asked about just inside it.
    u = std::clamp(u, du.Min() + 1e-7 * du.Length(), du.Max() - 1e-7 * du.Length());
    v = std::clamp(v, dv.Min() + 1e-7 * dv.Length(), dv.Max() - 1e-7 * dv.Length());
    bool in = false;
    for (const auto& p : loops)
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            if ((p[i].y > v) != (p[j].y > v) && u < (p[j].x - p[i].x) * (v - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

// Where a face turns from facing the viewer to facing away: n . (view direction) = 0, followed through a grid on the
// face's parameters (marching squares), each crossing refined along its grid edge. Each piece as points.
struct Outline {
    std::vector<ON_3dPoint> pts;
    std::vector<ON_3dVector> normals;  // the surface's, at each point
};

std::vector<Outline> silhouettes(const ON_BrepFace& f, const Projection& pr)
{
    std::vector<Outline> out;
    const ON_Surface* s = f.SurfaceOf();
    if (!s || s->IsPlanar(nullptr, 1e-9)) return out;
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    const int spans = std::max(s->SpanCount(0), s->SpanCount(1));
    const int n = std::clamp(8 * spans, 48, 160);
    // A value of exactly 0 counts as a little above it, so an outline lying along a grid line (a sphere's equator
    // seen from above) is still crossed by the cells beside it.
    auto g = [&](double u, double v) {
        ON_3dPoint p;
        ON_3dVector nrm;
        if (!s->EvNormal(u, v, p, nrm)) return 1e-300;
        const double x = nrm * pr.lookAt(p);
        return std::abs(x) < 1e-12 ? 1e-300 : x;
    };
    std::vector<double> us(size_t(n + 1)), vs(size_t(n + 1));
    for (int i = 0; i <= n; ++i) us[size_t(i)] = du.ParameterAt(double(i) / n), vs[size_t(i)] = dv.ParameterAt(double(i) / n);
    std::vector<double> val(size_t((n + 1) * (n + 1)));
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) val[size_t(j * (n + 1) + i)] = g(us[size_t(i)], vs[size_t(j)]);
    auto at = [&](int i, int j) { return val[size_t(j * (n + 1) + i)]; };
    const auto loops = trimPolygons(f);
    // The crossing on a grid edge (from corner a to corner b), refined by bisection; keyed by the edge.
    struct Hit {
        double u, v;
    };
    auto crossing = [&](int ia, int ja, int ib, int jb) {
        double u0 = us[size_t(ia)], v0 = vs[size_t(ja)], u1 = us[size_t(ib)], v1 = vs[size_t(jb)];
        double g0 = at(ia, ja);
        for (int k = 0; k < 30; ++k) {
            const double um = (u0 + u1) / 2, vm = (v0 + v1) / 2, gm = g(um, vm);
            if ((gm > 0) == (g0 > 0)) u0 = um, v0 = vm, g0 = gm;
            else u1 = um, v1 = vm;
        }
        return Hit{(u0 + u1) / 2, (v0 + v1) / 2};
    };
    // Grid edges: horizontal (i, j)-(i+1, j) as 2*(j*(n+1)+i), vertical (i, j)-(i, j+1) as 2*(...)+1.
    auto hkey = [&](int i, int j) { return long(2 * (j * (n + 1) + i)); };
    auto vkey = [&](int i, int j) { return long(2 * (j * (n + 1) + i) + 1); };
    std::unordered_map<long, Hit> hits;
    std::unordered_map<long, std::vector<long>> links;  // edge key -> the edge keys it joins to
    double scale = 0;
    for (double x : val) scale = std::max(scale, std::abs(x));
    const double flat = 1e-7 * std::max(scale, 1e-12);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double c[4] = {at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
            if (std::max({std::abs(c[0]), std::abs(c[1]), std::abs(c[2]), std::abs(c[3])}) < flat) continue;  // edge-on
            const long keys[4] = {hkey(i, j), vkey(i + 1, j), hkey(i, j + 1), vkey(i, j)};
            const int ends[4][4] = {{i, j, i + 1, j}, {i + 1, j, i + 1, j + 1}, {i, j + 1, i + 1, j + 1}, {i, j, i, j + 1}};
            const int pair[4][2] = {{0, 1}, {1, 2}, {3, 2}, {0, 3}};
            std::vector<int> crossed;
            for (int e = 0; e < 4; ++e)
                if ((c[pair[e][0]] > 0) != (c[pair[e][1]] > 0)) crossed.push_back(e);
            if (crossed.size() != 2 && crossed.size() != 4) continue;
            for (int e : crossed)
                if (!hits.count(keys[e])) hits[keys[e]] = crossing(ends[e][0], ends[e][1], ends[e][2], ends[e][3]);
            auto link = [&](int a, int b) {
                const Hit &ha = hits[keys[a]], &hb = hits[keys[b]];
                if (!onFace(loops, du, dv, (ha.u + hb.u) / 2, (ha.v + hb.v) / 2)) return;
                links[keys[a]].push_back(keys[b]);
                links[keys[b]].push_back(keys[a]);
            };
            if (crossed.size() == 2) link(crossed[0], crossed[1]);
            else link(0, 1), link(2, 3);  // a saddle: either pairing will do
        }
    // Chains: start at ends (one link) first, then what is left (closed loops).
    std::unordered_map<long, bool> used;
    auto walk = [&](long start) {
        Outline pts;
        std::vector<ON_2dPoint> uv;  // where each point is on the surface
        bool closed = false;
        long prev = -1, cur = start;
        while (true) {
            used[cur] = true;
            const Hit& h = hits[cur];
            pts.pts.push_back(s->PointAt(h.u, h.v));
            pts.normals.push_back(s->NormalAt(h.u, h.v));
            uv.push_back(ON_2dPoint(h.u, h.v));
            long next = -1;
            for (long k : links[cur])
                if (k != prev && !used[k]) {
                    next = k;
                    break;
                }
            if (next < 0) {
                // Closed: back to the start.
                for (long k : links[cur])
                    if (k == start && k != prev && pts.pts.size() > 2) {
                        pts.pts.push_back(pts.pts.front());
                        pts.normals.push_back(pts.normals.front());
                        closed = true;
                    }
                break;
            }
            prev = cur, cur = next;
        }
        // Batch 31C (docs/commands/ai_native_plan_check.md): an open chain's end can lie up to half a grid cell past
        // the face's trim (a segment is kept when its middle is on the face), out where nothing hides it: a hole's
        // hidden outline then showed as a 0.083 mm stub past the plate's top and bottom. Each end off the face is
        // brought back to where the segment leaves the face.
        if (!closed && uv.size() >= 2)
            for (const bool front : {true, false}) {
                const size_t e = front ? 0 : uv.size() - 1, in = front ? 1 : uv.size() - 2;
                if (onFace(loops, du, dv, uv[e].x, uv[e].y) || !onFace(loops, du, dv, uv[in].x, uv[in].y)) continue;
                ON_2dPoint off = uv[e], on = uv[in];
                for (int k = 0; k < 40; ++k) {
                    const ON_2dPoint m = 0.5 * (off + on);
                    if (onFace(loops, du, dv, m.x, m.y)) on = m;
                    else off = m;
                }
                pts.pts[e] = s->PointAt(on.x, on.y);
                pts.normals[e] = s->NormalAt(on.x, on.y);
            }
        if (pts.pts.size() >= 2) out.push_back(std::move(pts));
    };
    for (auto& [k, l] : links)
        if (l.size() == 1 && !used[k]) walk(k);
    for (auto& [k, l] : links)
        if (!used[k]) walk(k);
    return out;
}

// Whether the faces either side of an edge meet smoothly there (a tangent edge), and whether it is a seam (the same
// face both sides).
void edgeKind(const ON_BrepEdge& e, bool& seam, bool& tangent, double softAngle = 0, bool* soft = nullptr)
{
    seam = tangent = false;
    if (soft) *soft = false;
    if (e.TrimCount() != 2) return;
    const ON_BrepTrim* t0 = e.Trim(0);
    const ON_BrepTrim* t1 = e.Trim(1);
    if (!t0 || !t1) return;
    if (t0->Face() == t1->Face()) {
        seam = true;
        return;
    }
    tangent = true;
    for (double k : {0.2, 0.5, 0.8}) {
        ON_3dVector n[2];
        for (int s = 0; s < 2; ++s) {
            const ON_BrepTrim* t = s ? t1 : t0;
            const ON_BrepFace* f = t->Face();
            // The same place along the edge on each trim (a trim may run the other way).
            const double kk = t->m_bRev3d ? 1 - k : k;
            const ON_3dPoint uv = t->PointAt(t->Domain().ParameterAt(kk));
            if (!f) {
                tangent = false;
                return;
            }
            n[s] = f->NormalAt(uv.x, uv.y);
        }
        // Either way round (the faces' own orientations do not matter here).
        const double turn = std::min(ON_3dVector::Angle(n[0], n[1]), ON_3dVector::Angle(n[0], -n[1]));
        if (turn > 2.0 * ON_PI / 180) tangent = false;
        // Card 59D2: soft while every place folds less than softAngle.
        if (soft) {
            if (k == 0.2) *soft = true;
            if (turn > softAngle * ON_PI / 180) *soft = false;
            if (!tangent && !*soft) return;
        } else if (!tangent) {
            return;
        }
    }
    if (soft && tangent) *soft = false;
}

// ---------------------------------------------------------------- one line: hidden or not, projected

struct Out {
    std::vector<std::unique_ptr<ON_Curve>> visible, hidden;
};

std::unique_ptr<ON_Curve> projected(const ON_Curve& c, const Projection& pr)
{
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) return nullptr;
    if (!n.Transform(pr.xform())) return nullptr;
    // Flat now: z is 0 (the projection drops it).
    for (int i = 0; i < n.CVCount(); ++i) {
        double* cv = n.CV(i);
        cv[2] = 0;
    }
    if (n.IsLinear(1e-9)) return std::make_unique<ON_LineCurve>(n.PointAtStart(), n.PointAtEnd());
    return std::make_unique<ON_NurbsCurve>(n);
}

// Splits a flat curve where it turns straight back (seen edge-on, a circle goes there and back along a line).
void splitAtTurns(std::unique_ptr<ON_Curve> c, double minLength, std::vector<std::unique_ptr<ON_Curve>>& into)
{
    if (!c) return;
    const ON_Interval d = c->Domain();
    const int n = 200;
    std::vector<double> cuts;
    ON_3dPoint prev = c->PointAt(d.Min());
    ON_3dVector last = ON_3dVector::ZeroVector;
    for (int i = 1; i <= n; ++i) {
        const double t = d.ParameterAt(double(i) / n);
        const ON_3dPoint p = c->PointAt(t);
        ON_3dVector step = p - prev;
        if (step.Length() > 1e-12) {
            if (last.Length() > 0 && step * last < -0.5 * step.Length() * last.Length()) cuts.push_back(d.ParameterAt((i - 1.0) / n));
            last = step;
        }
        prev = p;
    }
    std::vector<double> at = {d.Min()};
    for (double t : cuts) at.push_back(t);
    at.push_back(d.Max());
    for (size_t i = 0; i + 1 < at.size(); ++i) {
        std::unique_ptr<ON_Curve> piece(c->DuplicateCurve());
        if (at.size() > 2 && !piece->Trim(ON_Interval(at[i], at[i + 1]))) continue;
        if (lengthOf(*piece) < minLength) continue;
        into.push_back(std::move(piece));
    }
}

// `normalAt` (the surface's normal at the line's parameter, for lines lying on a surface): a point there is tried a
// little way off the surface (see hiddenAt), so the surface's own mesh does not hide a line lying on it. `outline`: the
// line is an outline, where a point on its chord lies a hair inside the surface and a ray from there grazes it.
void drawLine(const ON_Curve& c, const Projection& pr, const Occluders& occ, double step, double minLength, bool wantHidden, Out& out,
              const std::function<ON_3dVector(double)>& normalAt = {}, bool outline = false, const Occluders* blocking = nullptr)
{
    auto hiddenAt = [&](double t, const ON_3dPoint& p) {
        if (!normalAt) return occ.hidden(pr, p);
        ON_3dVector n = normalAt(t);
        if (!n.Unitize()) return occ.hidden(pr, p);
        // An outline is edge-on to the view there: tried off the surface both ways.
        if (outline) return occ.hidden(pr, p + n * occ.eps) && occ.hidden(pr, p - n * occ.eps);
        // Otherwise moved off the surface on the side facing the viewer: out of the surface where it faces the
        // viewer (so it does not hide itself), into it where it faces away (where the near side hides it).
        double reach = 0;
        if (n * pr.towardViewer(p, reach) < 0) n = -n;
        return occ.hidden(pr, p + n * occ.eps);
    };
    const ON_Interval d = c.Domain();
    const double len = lengthOf(c);
    if (len < 1e-12) return;
    const int n = std::clamp(int(len / step), 8, 4000);
    std::vector<double> ts(size_t(n + 1));
    std::vector<char> vis(size_t(n + 1));
    for (int i = 0; i <= n; ++i) {
        ts[size_t(i)] = d.ParameterAt(double(i) / n);
        ON_2dPoint s;
        const ON_3dPoint p = c.PointAt(ts[size_t(i)]);
        vis[size_t(i)] = pr.to2d(p, s) && occ.kept(p) && !(blocking && blocking->hidden(pr, p)) ? (hiddenAt(ts[size_t(i)], p) ? 0 : 1)
                                                                                                    : 2;  // 2: behind the eye, cut away or blocked
    }
    // A few samples flicking the other way between two runs the same (a grazing ray, a sliver of mesh): taken as
    // their neighbours.
    for (int pass = 0; pass < 2; ++pass) {
        size_t a = 0;
        while (a <= size_t(n)) {
            size_t b = a;
            while (b + 1 <= size_t(n) && vis[b + 1] == vis[a]) ++b;
            if (a > 0 && b < size_t(n) && b - a < 3 && vis[a - 1] == vis[b + 1])
                for (size_t k = a; k <= b; ++k) vis[k] = vis[a - 1];
            a = b + 1;
        }
    }
    // Batch 31C: the same for one sample at either end of a line, against a long run beside it (a hidden line ending on
    // a face, its last point seen along the face where the ray grazes it): not a stub of its own.
    if (n >= 8) {
        if (vis[0] != 2 && vis[1] != 2 && vis[0] != vis[1] && vis[1] == vis[2] && vis[2] == vis[3]) vis[0] = vis[1];
        const size_t z = size_t(n);
        if (vis[z] != 2 && vis[z - 1] != 2 && vis[z] != vis[z - 1] && vis[z - 1] == vis[z - 2] && vis[z - 2] == vis[z - 3])
            vis[z] = vis[z - 1];
    }
    // Runs, their ends refined where visibility changes.
    size_t i = 0;
    while (i <= size_t(n)) {
        size_t j = i;
        while (j + 1 <= size_t(n) && vis[j + 1] == vis[i]) ++j;
        double a = ts[i], b = ts[j];
        auto refine = [&](double t0, double t1, char want) {  // the change between t0 (want) and t1 (not)
            for (int k = 0; k < 16; ++k) {
                const double m = (t0 + t1) / 2;
                ON_2dPoint s;
                const ON_3dPoint p = c.PointAt(m);
                const char v = pr.to2d(p, s) && occ.kept(p) && !(blocking && blocking->hidden(pr, p)) ? (hiddenAt(m, p) ? 0 : 1) : 2;
                if (v == want) t0 = m;
                else t1 = m;
            }
            return (t0 + t1) / 2;
        };
        if (i > 0) a = refine(ts[i], ts[i - 1], vis[i]);
        if (j < size_t(n)) b = refine(ts[j], ts[j + 1], vis[i]);
        if (vis[i] != 2 && (vis[i] == 1 || wantHidden) && b > a) {
            std::unique_ptr<ON_Curve> piece(c.DuplicateCurve());
            if (piece && (std::abs(a - d.Min()) < 1e-15 && std::abs(b - d.Max()) < 1e-15 ? true : piece->Trim(ON_Interval(a, b))))
                splitAtTurns(projected(*piece, pr), minLength, vis[i] == 1 ? out.visible : out.hidden);
        }
        i = j + 1;
    }
}

// ---------------------------------------------------------------- the same line twice: kept once

struct Kept {
    double cell = 1, tol = 1e-3;
    std::unordered_map<long long, std::vector<std::pair<ON_2dPoint, ON_2dPoint>>> grid;
    long long key(int x, int y) const { return (long long)(x) * 2000003LL + y; }
    void add(const ON_Curve& c)
    {
        const auto pts = samples(c);
        for (size_t i = 1; i < pts.size(); ++i) {
            const ON_2dPoint a = pts[i - 1], b = pts[i];
            const int x0 = int(std::floor(std::min(a.x, b.x) / cell)) - 1, x1 = int(std::floor(std::max(a.x, b.x) / cell)) + 1;
            const int y0 = int(std::floor(std::min(a.y, b.y) / cell)) - 1, y1 = int(std::floor(std::max(a.y, b.y) / cell)) + 1;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) grid[key(x, y)].push_back({a, b});
        }
    }
    bool near(const ON_2dPoint& p) const
    {
        auto it = grid.find(key(int(std::floor(p.x / cell)), int(std::floor(p.y / cell))));
        if (it == grid.end()) return false;
        for (const auto& [a, b] : it->second) {
            const ON_2dVector ab = b - a;
            const double l2 = ab * ab;
            const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
            if ((a + t * ab).DistanceTo(p) <= tol) return true;
        }
        return false;
    }
    // The parts of `c` not lying on lines kept already (a line partly drawn already keeps only the rest).
    std::vector<std::unique_ptr<ON_Curve>> uncovered(const ON_Curve& c, double minLength) const
    {
        std::vector<std::unique_ptr<ON_Curve>> out;
        const ON_Interval d = c.Domain();
        const int n = ON_LineCurve::Cast(&c) ? 32 : 128;
        auto at = [&](double t) {
            const ON_3dPoint p = c.PointAt(t);
            return near(ON_2dPoint(p.x, p.y));
        };
        std::vector<char> on(size_t(n + 1));
        std::vector<double> ts(size_t(n + 1));
        bool any = false, all = true;
        for (int i = 0; i <= n; ++i) {
            ts[size_t(i)] = d.ParameterAt(double(i) / n);
            on[size_t(i)] = at(ts[size_t(i)]);
            any = any || on[size_t(i)];
            all = all && on[size_t(i)];
        }
        if (all) return out;  // the whole line lies on kept ones
        // Otherwise only a stretch lying along a kept line counts: where lines meet at a corner or cross, a little of
        // each lies within reach of the other, and that is not drawn twice.
        {
            size_t a = 0;
            while (a <= size_t(n)) {
                size_t b = a;
                while (b + 1 <= size_t(n) && on[b + 1] == on[a]) ++b;
                if (on[a]) {
                    const double run = c.PointAt(ts[b]).DistanceTo(c.PointAt(ts[a]));
                    if (run < 6 * tol) {
                        for (size_t k = a; k <= b; ++k) on[k] = 0;
                    }
                }
                a = b + 1;
            }
            all = std::all_of(on.begin(), on.end(), [](char v) { return v != 0; });
            any = std::any_of(on.begin(), on.end(), [](char v) { return v != 0; });
        }
        if (all) return out;
        if (!any) {
            out.emplace_back(c.DuplicateCurve());
            return out;
        }
        size_t i = 0;
        while (i <= size_t(n)) {
            size_t j = i;
            while (j + 1 <= size_t(n) && on[j + 1] == on[i]) ++j;
            if (!on[i]) {
                auto edge = [&](double inside, double outside) {  // where it meets the kept line
                    for (int k = 0; k < 12; ++k) {
                        const double m = (inside + outside) / 2;
                        if (at(m)) outside = m;
                        else inside = m;
                    }
                    return (inside + outside) / 2;
                };
                const double a = i > 0 ? edge(ts[i], ts[i - 1]) : d.Min();
                const double b = j < size_t(n) ? edge(ts[j], ts[j + 1]) : d.Max();
                std::unique_ptr<ON_Curve> piece(c.DuplicateCurve());
                if (b > a && piece->Trim(ON_Interval(a, b)) && lengthOf(*piece) >= minLength) out.push_back(std::move(piece));
            }
            i = j + 1;
        }
        return out;
    }
    bool covers(const ON_Curve& c) const
    {
        for (const ON_2dPoint& p : samples(c)) {
            auto it = grid.find(key(int(std::floor(p.x / cell)), int(std::floor(p.y / cell))));
            if (it == grid.end()) return false;
            bool near = false;
            for (const auto& [a, b] : it->second) {
                const ON_2dVector ab = b - a;
                const double l2 = ab * ab;
                const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
                if ((a + t * ab).DistanceTo(p) <= tol) {
                    near = true;
                    break;
                }
            }
            if (!near) return false;
        }
        return true;
    }
    static std::vector<ON_2dPoint> samples(const ON_Curve& c)
    {
        std::vector<ON_2dPoint> out;
        const ON_Interval d = c.Domain();
        const int n = ON_LineCurve::Cast(&c) ? 8 : 48;
        for (int i = 0; i <= n; ++i) {
            const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
            out.push_back(ON_2dPoint(p.x, p.y));
        }
        return out;
    }
};

}  // namespace

Make2DResult make2D(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const Make2DView& view,
                    const Make2DOptions& options, double tol)
{
    Make2DResult result;
    Projection pr{view};
    ON_BoundingBox all;
    for (const auto& g : objects)
        if (g) g->GetBoundingBox(all, true);
    if (!all.IsValid()) return result;
    const double size = std::max(all.Diagonal().Length(), 1e-6);
    // In a perspective drawing, sizes are as they are at the middle of the objects.
    if (view.perspective) {
        const double z = (all.Center() - view.eye) * view.forward;
        pr.v.focal = z > 0 ? z : size;
    }
    // Everything selected hides what is behind it.
    Occluders occ;
    occ.eps = std::max(6e-4 * size, 10 * tol);
    occ.keep = options.keep;
    for (const auto& g : objects)
        if (g && (ON_Brep::Cast(g.get()) || ON_Mesh::Cast(g.get())))
        {
            // Breps meshed finer than for display (the margin below which nothing counts as in the way follows it).
            if (const auto* b = ON_Brep::Cast(g.get())) {
                MeshSettings fine;
                fine.maxDeviation = 1.5e-4 * size;
                fine.maxAngle = 4;
                fine.maxPerSpan = 64;
                addMesh(occ, meshBrepShrunk(*b, fine));  // card 61E: no chords across an OCCT fillet
            } else if (auto m = cachedMesh(g)) {
                addMesh(occ, *m);
            }
        }
    occ.build(pr);
    for (const auto& c : options.covers) occ.addCover(pr, c);
    // Make2DOptions::occluders: what they hide is not drawn at all (neither visible nor hidden: a hidden line is the
    // drawing's own back edge, not one behind something else).
    Occluders blk;
    blk.eps = occ.eps;
    blk.keep = options.keep;
    for (const auto& g : options.occluders) {
        if (const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr) {
            MeshSettings fine;
            fine.maxDeviation = 1.5e-4 * size;
            fine.maxAngle = 4;
            fine.maxPerSpan = 64;
            addMesh(blk, meshBrepShrunk(*b, fine));
        } else if (g && ON_Mesh::Cast(g.get())) {
            if (auto m = cachedMesh(g)) addMesh(blk, *m);
        }
    }
    blk.build(pr);
    const Occluders* blocking = options.occluders.empty() ? nullptr : &blk;

    // The lines: curves, edges (no seams; tangent ones if wanted), outlines; mesh edges at boundaries and creases.
    std::vector<std::unique_ptr<ON_Curve>> lines;
    std::vector<std::function<ON_3dVector(double)>> lineNormals;  // per line: the surface's normal along it, or none
    std::vector<char> lineOutline;                                 // per line: an outline
    std::vector<Make2DLine> lineKind;                              // card 59D2: per line, what it is
    std::vector<int> lineSource;                                   // and its object
    int source = -1;
    auto tag = [&](Make2DLine k) {
        lineKind.resize(lines.size(), Make2DLine::Curve);
        lineSource.resize(lines.size(), -1);
        lineKind.back() = k;
        lineSource.back() = source;
    };
    for (const auto& g : objects) {
        ++source;
        if (!g) continue;
        if (const auto* c = ON_Curve::Cast(g.get())) {
            lines.emplace_back(c->DuplicateCurve());
            tag(Make2DLine::Curve);
        } else if (const auto* b = ON_Brep::Cast(g.get())) {
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                const ON_BrepEdge& e = b->m_E[ei];
                if (e.m_edge_index < 0 || !e.EdgeCurveOf()) continue;
                bool seam = false, tangent = false, soft = false;
                edgeKind(e, seam, tangent, options.kinds ? options.softAngle : 0, options.kinds ? &soft : nullptr);
                if (seam || (tangent && !options.tangents)) continue;
                lines.emplace_back(e.DuplicateCurve());
                tag(e.TrimCount() < 2 ? Make2DLine::Boundary : soft || tangent ? Make2DLine::SoftEdge : Make2DLine::Edge);
            }
            for (int fi = 0; fi < b->m_F.Count(); ++fi)
                for (auto& o : silhouettes(b->m_F[fi], pr)) {
                    ON_Polyline pl;
                    for (const ON_3dPoint& p : o.pts) pl.Append(p);
                    if (pl.Count() < 2) continue;
                    lines.push_back(std::make_unique<ON_PolylineCurve>(pl));
                    tag(Make2DLine::Outline);
                    lineNormals.resize(lines.size());
                    lineOutline.resize(lines.size());
                    lineOutline.back() = 1;
                    // A polyline's parameter is the point's index: the normal in between, blended.
                    auto ns = std::make_shared<std::vector<ON_3dVector>>(std::move(o.normals));
                    lineNormals.back() = [ns](double t) {
                        const int i = std::clamp(int(std::floor(t)), 0, int(ns->size()) - 1);
                        const int j = std::min(i + 1, int(ns->size()) - 1);
                        return (*ns)[size_t(i)] * (1 - (t - i)) + (*ns)[size_t(j)] * (t - i);
                    };
                }
            // Structure lines (docs/commands/make2d.md, StructureLines): as the viewports draw them, the isocurves at
            // the interior knots of each untrimmed face.
            if (options.structure)
                for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                    if (!b->FaceIsSurface(fi)) continue;
                    const ON_Surface* srf = b->m_F[fi].SurfaceOf();
                    ON_NurbsSurface ns;
                    if (!srf || !srf->GetNurbForm(ns)) continue;
                    for (int dir = 0; dir < 2; ++dir) {
                        std::vector<double> at;
                        const int order = ns.Order(dir), cvs = ns.CVCount(dir);
                        double prev = ns.Knot(dir, order - 2);
                        for (int k = order - 1; k < cvs - 1; ++k) {
                            const double t = ns.Knot(dir, k);
                            if (t > prev) at.push_back(t);
                            prev = std::max(prev, t);
                        }
                        if (cvs == order && order > 2) {
                            const ON_Interval d = ns.Domain(dir);
                            const int extra = std::max(1, (order - 1) / 2);
                            for (int k = 1; k <= extra; ++k) at.push_back(d.ParameterAt(double(k) / (extra + 1)));
                        }
                        for (double t : at) {
                            std::unique_ptr<ON_Curve> iso(ns.IsoCurve(1 - dir, t));
                            if (!iso) continue;
                            lines.push_back(std::move(iso));
                            tag(Make2DLine::Curve);
                            lineNormals.resize(lines.size());
                            // Along the isocurve the other parameter runs; this one stays at t.
                            auto surface = std::make_shared<ON_NurbsSurface>(ns);
                            lineNormals.back() = [surface, dir, t](double s) {
                                return dir == 0 ? surface->NormalAt(t, s) : surface->NormalAt(s, t);
                            };
                        }
                    }
                }
        } else if (const auto* m = ON_Mesh::Cast(g.get())) {
            // Edges with one face (the boundary) or where the faces fold by more than 30 degrees.
            ON_Mesh copy(*m);
            copy.ComputeFaceNormals();
            std::map<std::pair<int, int>, std::vector<int>> faces;
            for (int fi = 0; fi < copy.FaceCount(); ++fi) {
                const ON_MeshFace& f = copy.m_F[fi];
                const int k = f.IsQuad() ? 4 : 3;
                for (int s = 0; s < k; ++s) {
                    int a = f.vi[s], bb = f.vi[(s + 1) % k];
                    if (a > bb) std::swap(a, bb);
                    faces[{a, bb}].push_back(fi);
                }
            }
            for (const auto& [e, fs] : faces) {
                bool keep = fs.size() == 1;
                Make2DLine k = Make2DLine::Boundary;
                if (fs.size() == 2) {
                    const ON_3dVector n0(copy.m_FN[fs[0]]), n1(copy.m_FN[fs[1]]);
                    const double fold = ON_3dVector::Angle(n0, n1);
                    keep = fold > 30.0 * ON_PI / 180;
                    k = Make2DLine::MeshCrease;
                    if (!keep && options.meshOutlines) {
                        const ON_3dPoint mid = 0.5 * (ON_3dPoint(copy.m_V[e.first]) + ON_3dPoint(copy.m_V[e.second]));
                        const ON_3dVector look = pr.lookAt(mid);
                        keep = (n0 * look) * (n1 * look) < 0;
                        k = Make2DLine::Outline;
                    }
                    if (!keep && options.kinds && fold > options.softAngle * ON_PI / 180) keep = true, k = Make2DLine::MeshSoft;
                }
                if (keep) {
                    lines.push_back(std::make_unique<ON_LineCurve>(ON_3dPoint(copy.m_V[e.first]), ON_3dPoint(copy.m_V[e.second])));
                    tag(k);
                }
            }
        }
    }

    Out out;
    const double step = 2e-3 * size, minLength = 1e-4 * size;
    lineNormals.resize(lines.size());
    lineOutline.resize(lines.size());
    lineKind.resize(lines.size(), Make2DLine::Curve);
    lineSource.resize(lines.size(), -1);
    std::vector<size_t> visibleFrom;  // per visible piece: the line it came from
    for (size_t i = 0; i < lines.size(); ++i) {
        if (options.progress && i % 16 == 0 && !options.progress(double(i) / double(lines.size()))) {
            result.stopped = true;
            return result;
        }
        if (lines[i]) drawLine(*lines[i], pr, occ, step, minLength, options.hidden, out, lineNormals[i], lineOutline[i] != 0, blocking);
        visibleFrom.resize(out.visible.size(), i);
    }

    // A line drawn twice (an edge behind another, a circle seen edge-on): kept once; hidden ones under visible ones go.
    Kept kept;
    kept.tol = 1e-3 * size;
    kept.cell = std::max(4 * kept.tol, size / 200);
    std::vector<std::unique_ptr<ON_Curve>> visible, hidden;
    // Longer lines first, so a short piece lying on a long one is the one dropped. Card 59D2: with kinds, a line of a
    // telling kind (an outline, an edge) before a softer one lying in the same place.
    auto rank = [](Make2DLine k) {
        return k == Make2DLine::Outline || k == Make2DLine::Edge || k == Make2DLine::Boundary || k == Make2DLine::MeshCrease ? 0 : 1;
    };
    std::vector<size_t> order(out.visible.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::vector<double> lengths(out.visible.size());
    for (size_t i = 0; i < out.visible.size(); ++i) lengths[i] = lengthOf(*out.visible[i]);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (options.kinds) {
            const int ra = rank(lineKind[visibleFrom[a]]), rb = rank(lineKind[visibleFrom[b]]);
            if (ra != rb) return ra < rb;
        }
        return lengths[a] > lengths[b];
    });
    std::stable_sort(out.hidden.begin(), out.hidden.end(), [](const auto& a, const auto& b) { return lengthOf(*a) > lengthOf(*b); });
    // Pieces shorter than this left over from a line partly drawn already are dropped (slivers).
    const double sliver = 4 * kept.tol;
    for (size_t oi : order)
        for (auto& piece : kept.uncovered(*out.visible[oi], sliver)) {
            kept.add(*piece);
            visible.push_back(std::move(piece));
            if (options.kinds) result.visibleKind.push_back(lineKind[visibleFrom[oi]]), result.visibleSource.push_back(lineSource[visibleFrom[oi]]);
        }
    for (auto& c : out.hidden)
        for (auto& piece : kept.uncovered(*c, sliver)) {
            kept.add(*piece);
            hidden.push_back(std::move(piece));
        }
    // Card 59D2: whether a visible line lies on the outer silhouette: a point a little to one side of it in the drawing
    // is covered by none of the objects (tried at a few places along it; most of them decide).
    if (options.kinds) {
        std::vector<std::array<ON_2dPoint, 3>> tri2(occ.tris.size());
        for (size_t t = 0; t < occ.tris.size(); ++t)
            for (size_t k = 0; k < 3; ++k) pr.to2d(occ.tris[t][k], tri2[t][k]);
        auto coveredAt = [&](const ON_2dPoint& s) {
            const int x = int(std::floor((s.x - occ.x0) / occ.cell)), y = int(std::floor((s.y - occ.y0) / occ.cell));
            if (occ.grid.empty() || x < 0 || y < 0 || x >= occ.nx || y >= occ.ny) return false;
            for (int i : occ.grid[size_t(y * occ.nx + x)]) {
                const auto& t = tri2[size_t(i)];
                const double d1 = (s.x - t[1].x) * (t[0].y - t[1].y) - (t[0].x - t[1].x) * (s.y - t[1].y);
                const double d2 = (s.x - t[2].x) * (t[1].y - t[2].y) - (t[1].x - t[2].x) * (s.y - t[2].y);
                const double d3 = (s.x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (s.y - t[0].y);
                const bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
                if (!(neg && pos)) return true;
            }
            return false;
        };
        const double off = 4e-3 * size;
        for (const auto& c : visible) {
            int outer = 0, tried = 0;
            const ON_Interval d = c->Domain();
            for (double f : {0.2, 0.5, 0.8}) {
                ON_3dPoint p;
                ON_3dVector tan;
                if (!c->Ev1Der(d.ParameterAt(f), p, tan)) continue;
                ON_2dVector n2(-tan.y, tan.x);
                if (!n2.Unitize()) continue;
                ++tried;
                const ON_2dPoint s(p.x, p.y);
                if (!coveredAt(s + off * n2) || !coveredAt(s - off * n2)) ++outer;
            }
            result.visibleOuter.push_back(char(tried > 0 && 2 * outer > tried));
        }
    }
    for (const auto* list : {&visible, &hidden})
        for (const auto& c : *list) c->GetBoundingBox(result.box, true);
    result.visible = std::move(visible);
    result.hidden = std::move(hidden);
    return result;
}

}  // namespace dn
