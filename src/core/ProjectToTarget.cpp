// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ProjectToTarget (docs/commands/remesh_retopo.md). See ProjectToTarget.h.
#include "core/ProjectToTarget.h"

#include <algorithm>
#include <functional>
#include <array>
#include <cmath>
#include <map>
#include <thread>
#include <vector>

#include "core/IsoRemesh.h"
#include "core/MeshWeld.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

// Where p lands on the target: along n (both ways, not further than `reach`) or the nearest point.
P3 landing(const TriangleTree& T, const P3& p, const V3& n, bool alongNormal, double reach)
{
    if (alongNormal && n.IsValid() && n.Length() > 0) {
        double t = 0;
        if (T.ray(p, n, t, nullptr, true) && std::abs(t) <= reach) return p + t * n;
    }
    const auto q = T.nearest(p);
    return q.triangle >= 0 ? q.point : p;
}

std::vector<const ON_SubDVertex*> verticesOf(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> vs;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) vs.push_back(v);
    return vs;
}

V3 limitNormal(const ON_SubDVertex* v)
{
    const ON_SubDFace* f = v->FaceCount() ? v->Face(0) : nullptr;
    V3 n = v->SurfaceNormal(f, true);
    if (!n.IsValid() || !n.Unitize()) n = V3(0, 0, 0);
    return n;
}

bool onOpenEdge(const ON_SubDVertex* v)
{
    for (unsigned e = 0; e < v->EdgeCount(); ++e)
        if (const ON_SubDEdge* E = v->Edge(e); E && E->FaceCount() < 2) return true;
    return false;
}

bool onInteriorCrease(const ON_SubDVertex* v)
{
    for (unsigned e = 0; e < v->EdgeCount(); ++e)
        if (const ON_SubDEdge* E = v->Edge(e); E && E->FaceCount() == 2 && E->IsCrease()) return true;
    return false;
}

}  // namespace

int interiorCreaseCount(const ON_SubD& s)
{
    int n = 0;
    ON_SubDEdgeIterator it(s);
    for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
        if (e->FaceCount() == 2 && e->IsCrease()) ++n;
    return n;
}

std::unique_ptr<ON_SubD> projectSubDToTarget(const ON_SubD& s0, const TriangleTree& target, const ProjectToTargetSettings& P,
                                             std::string* why, const std::function<bool(double)>& progress, ProjectToTargetReport* report)
{
    ProjectToTargetReport rep;
    rep.creasesBefore = interiorCreaseCount(s0);
    auto go = [&](double f) { return !progress || progress(f); };
    if (target.empty()) {
        if (why) *why = "The target has no surface.";
        return nullptr;
    }
    auto s = std::make_unique<ON_SubD>(s0);
    const double reach = target.box().Diagonal().Length() * 0.25;
    const int its = std::max(1, P.iterations);
    const double smooth = std::clamp(P.smooth, 0.0, 1.0);
    for (int it = 0; it < its; ++it) {
        if (it > 0 && !s->GlobalSubdivide(1)) {
            if (why) *why = "The SubD could not be subdivided.";
            return nullptr;
        }
        if (it > 0) s->ClearInactiveLevels();  // with the old level still in, a creased SubD's subdivision is not valid
        s->ClearEvaluationCache();
        const auto vs = verticesOf(*s);
        const int rounds = std::max(2, P.rounds);
        // Points on the lines to keep (KeepOn): they do not slide, and are fitted onto the line itself.
        std::vector<char> kept(vs.size(), 0);
        std::vector<int> keptLine(vs.size(), -1);
        auto onLine = [&](const P3& p, int li) {
            const auto& line = P.keepOn[size_t(li)];
            P3 best = p;
            double bd = 1e300;
            for (size_t k = 0; k + 1 < line.size(); ++k) {
                const V3 d = line[k + 1] - line[k];
                const double l2 = d * d;
                const double t = l2 > 0 ? std::clamp(((p - line[k]) * d) / l2, 0.0, 1.0) : 0.0;
                const P3 q = line[k] + t * d;
                if (const double e = p.DistanceTo(q); e < bd) bd = e, best = q;
            }
            return best;
        };
        if (!P.keepOn.empty() && !vs.empty()) {
            double edge = 0;
            int ne = 0;
            for (const ON_SubDVertex* v : vs)
                for (unsigned e = 0; e < v->EdgeCount(); ++e) {
                    edge += v->ControlNetPoint().DistanceTo(v->Edge(e)->OtherEndVertex(v)->ControlNetPoint());
                    ++ne;
                }
            const double tol = 0.2 * (ne ? edge / ne : 0);
            for (size_t i = 0; i < vs.size(); ++i) {
                const P3 L = vs[i]->SurfacePoint();
                for (size_t li = 0; li < P.keepOn.size() && !kept[i]; ++li)
                    if (L.DistanceTo(onLine(L, int(li))) < tol) kept[i] = 1, keptLine[i] = int(li);
            }
        }
        // Card FIT-B: points on creases held; a half model's open edges on a world plane kept in it.
        std::vector<char> fixedPt(vs.size(), 0);
        std::vector<int> mirrorAxis(vs.size(), -1);
        {
            ON_BoundingBox box;
            for (const ON_SubDVertex* v : vs) box.Set(v->ControlNetPoint(), box.IsValid());
            const double tol = box.IsValid() ? 1e-5 * box.Diagonal().Length() + 1e-9 : 1e-9;
            std::string planes;
            for (int k = 0; k < 3 && P.keepMirrorPlane && box.IsValid(); ++k) {
                if (!(box.m_min[k] >= -tol || box.m_max[k] <= tol)) continue;  // the net on both sides: not a half
                int on = 0;
                for (size_t i = 0; i < vs.size(); ++i)
                    if (std::abs(vs[i]->ControlNetPoint()[k]) < tol && onOpenEdge(vs[i])) mirrorAxis[i] = k, ++on;
                if (on >= 2) planes += std::string(planes.empty() ? "" : ", ") + char('x' + k) + " = 0";
                else
                    for (auto& a : mirrorAxis)
                        if (a == k) a = -1;
            }
            rep.mirrorPlanes = planes;
            rep.fixedPoints = rep.mirrorPoints = 0;
            for (size_t i = 0; i < vs.size(); ++i) {
                if (P.keepCreases && onInteriorCrease(vs[i])) fixedPt[i] = 1;
                if (fixedPt[i] || kept[i]) ++rep.fixedPoints;
                if (mirrorAxis[i] >= 0) ++rep.mirrorPoints;
            }
        }
        // Each point's neighbours (for the fairness pull).
        std::vector<std::vector<size_t>> nbr(vs.size());
        {
            std::map<const ON_SubDVertex*, size_t> at;
            for (size_t i = 0; i < vs.size(); ++i) at[vs[i]] = i;
            for (size_t i = 0; i < vs.size(); ++i)
                for (unsigned e = 0; e < vs[i]->EdgeCount(); ++e)
                    if (const ON_SubDEdge* E = vs[i]->Edge(e))
                        if (auto f = at.find(E->OtherEndVertex(vs[i])); f != at.end()) nbr[i].push_back(f->second);
        }
        const double fair = std::clamp(P.fair, 0.0, 1.0);
        for (int r = 0; r < rounds; ++r) {
            std::vector<P3> next(vs.size());
            // Slide along the surface towards the neighbours (not in the last rounds, so the fit settles exactly).
            const double w = r < rounds - 4 ? smooth * 0.5 : 0;
            for (size_t i = 0; i < vs.size(); ++i) {
                const ON_SubDVertex* v = vs[i];
                P3 p = v->ControlNetPoint();
                if (w > 0 && !kept[i] && !fixedPt[i] && v->IsSmooth() && v->EdgeCount() > 0) {
                    V3 mean(0, 0, 0);
                    for (unsigned e = 0; e < v->EdgeCount(); ++e) mean += V3(v->Edge(e)->OtherEndVertex(v)->ControlNetPoint());
                    mean /= double(v->EdgeCount());
                    V3 d = P3(mean) - p;
                    const V3 n = limitNormal(v);
                    d -= n * (n * d);
                    p += w * d;
                }
                next[i] = p;
            }
            if (w > 0) {
                for (size_t i = 0; i < vs.size(); ++i) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
                s->ClearEvaluationCache();
            }
            // Each control point moved by how far its limit point is from the target.
            double worst = 0;
            for (size_t i = 0; i < vs.size(); ++i) {
                const P3 C = vs[i]->ControlNetPoint();
                if (fixedPt[i]) {
                    next[i] = C;
                    continue;
                }
                const P3 L = vs[i]->SurfacePoint();
                const P3 T = keptLine[i] >= 0 ? onLine(L, keptLine[i]) : landing(target, L, limitNormal(vs[i]), P.alongNormal, reach);
                worst = std::max(worst, T.DistanceTo(L));
                next[i] = C + (T - L);
                if (mirrorAxis[i] >= 0) next[i][mirrorAxis[i]] = C[mirrorAxis[i]];
            }
            // Card FIT-B: the fairness pull, on the free points inside the net (open-edge points are pulled along their
            // open neighbours only, so a boundary stays a fair curve).
            if (fair > 0) {
                std::vector<P3> faired = next;
                for (size_t i = 0; i < vs.size(); ++i) {
                    if (fixedPt[i] || kept[i] || nbr[i].empty()) continue;
                    const bool open = onOpenEdge(vs[i]);
                    V3 mean(0, 0, 0);
                    int n = 0;
                    for (size_t j : nbr[i]) {
                        if (open && !onOpenEdge(vs[j])) continue;
                        mean += V3(next[j]), ++n;
                    }
                    if (n < 2) continue;
                    mean /= double(n);
                    faired[i] = next[i] + fair * 0.5 * (P3(mean) - next[i]);
                    if (mirrorAxis[i] >= 0) faired[i][mirrorAxis[i]] = next[i][mirrorAxis[i]];
                }
                next.swap(faired);
            }
            for (size_t i = 0; i < vs.size(); ++i) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
            s->ClearEvaluationCache();
            if (!go((it + (r + 1.0) / rounds) / its)) {
                if (why) *why = "Cancelled.";
                return nullptr;
            }
            if (w == 0 && fair == 0 && worst < 1e-9) break;
        }
    }
    s->UpdateAllTagsAndSectorCoefficients(true);
    s->ClearEvaluationCache();
    rep.creasesAfter = interiorCreaseCount(*s);
    if (report) *report = rep;
    return s;
}

ON_Mesh splitMeshFaces(const ON_Mesh& m0)
{
    ON_Mesh out;
    std::map<std::pair<int, int>, int> mid;
    for (int i = 0; i < m0.m_V.Count(); ++i) out.SetVertex(i, m0.Vertex(i));
    auto middle = [&](int a, int b) {
        const auto k = std::make_pair(std::min(a, b), std::max(a, b));
        auto it = mid.find(k);
        if (it != mid.end()) return it->second;
        const int vi = out.m_V.Count();
        out.SetVertex(vi, 0.5 * (m0.Vertex(a) + m0.Vertex(b)));
        mid.emplace(k, vi);
        return vi;
    };
    for (int f = 0; f < m0.m_F.Count(); ++f) {
        const ON_MeshFace& F = m0.m_F[f];
        if (F.IsQuad()) {
            const int c = out.m_V.Count();
            out.SetVertex(c, 0.25 * (m0.Vertex(F.vi[0]) + m0.Vertex(F.vi[1]) + m0.Vertex(F.vi[2]) + m0.Vertex(F.vi[3])));
            int e[4];
            for (int k = 0; k < 4; ++k) e[k] = middle(F.vi[k], F.vi[(k + 1) % 4]);
            for (int k = 0; k < 4; ++k) out.SetQuad(out.m_F.Count(), F.vi[k], e[k], c, e[(k + 3) % 4]);
        } else {
            const int a = middle(F.vi[0], F.vi[1]), b = middle(F.vi[1], F.vi[2]), c = middle(F.vi[2], F.vi[0]);
            out.SetTriangle(out.m_F.Count(), F.vi[0], a, c);
            out.SetTriangle(out.m_F.Count(), a, F.vi[1], b);
            out.SetTriangle(out.m_F.Count(), c, b, F.vi[2]);
            out.SetTriangle(out.m_F.Count(), a, b, c);
        }
    }
    return out;
}

namespace {

// fn(i) for every i below n, on up to eight threads (each i on its own: what fn writes for one i no other i reads).
template <class Fn>
void forEach(int n, const Fn& fn)
{
    const int nt = n < 4000 ? 1 : int(std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
    if (nt <= 1) {
        for (int i = 0; i < n; ++i) fn(i);
        return;
    }
    std::vector<std::thread> pool;
    for (int t = 0; t < nt; ++t)
        pool.emplace_back([&, t] {
            const int from = int(std::int64_t(n) * t / nt), to = int(std::int64_t(n) * (t + 1) / nt);
            for (int i = from; i < to; ++i) fn(i);
        });
    for (auto& th : pool) th.join();
}

// Each point's neighbours along edges, once each.
std::vector<std::vector<int>> neighboursOnce(const ON_Mesh& m)
{
    std::vector<std::vector<int>> nb(static_cast<size_t>(m.m_V.Count()));
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) nb[size_t(F.vi[i])].push_back(F.vi[(i + 1) % k]), nb[size_t(F.vi[(i + 1) % k])].push_back(F.vi[i]);
    }
    for (auto& l : nb) {
        std::sort(l.begin(), l.end());
        l.erase(std::unique(l.begin(), l.end()), l.end());
    }
    return nb;
}

// Faces more than `ratio` times as long as wide, and faces without area (a corner twice as stored, or all on a line).
void longAndFlat(const ON_Mesh& m, double ratio, int& longOnes, int& flat)
{
    longOnes = flat = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        bool same = false;
        double longest = 0, twice = 0;
        for (int i = 0; i < k; ++i) {
            const ON_3fPoint a = m.m_V[F.vi[i]], b = m.m_V[F.vi[(i + 1) % k]];
            if (a == b) same = true;
            longest = std::max(longest, P3(a).DistanceTo(P3(b)));
        }
        for (int i = 1; i + 1 < k; ++i) twice += ON_CrossProduct(P3(m.m_V[F.vi[i]]) - P3(m.m_V[F.vi[0]]), P3(m.m_V[F.vi[i + 1]]) - P3(m.m_V[F.vi[0]])).Length();
        if (k == 4) twice /= 2;  // a quad's width: its area over its longest side
        if (same || twice <= 1e-12 * longest * longest) ++flat;
        else if (longest * longest > ratio * twice) ++longOnes;
    }
}

// The points of `m` set to `p`, its vertex normals worked out again.
void setPoints(ON_Mesh& m, const std::vector<P3>& p)
{
    for (int i = 0; i < m.m_V.Count(); ++i) m.SetVertex(i, p[size_t(i)]);
    m.ComputeVertexNormals();
}

// One slide along the surface: every point towards the mean of its neighbours by `by`, without the part along its
// normal.
void slide(const ON_Mesh& m, const std::vector<std::vector<int>>& nb, std::vector<P3>& p, double by)
{
    const size_t nv = p.size();
    std::vector<P3> q(p);
    for (size_t i = 0; i < nv; ++i) {
        if (nb[i].empty()) continue;
        V3 mean(0, 0, 0);
        for (int j : nb[i]) mean += V3(p[size_t(j)]);
        mean /= double(nb[i].size());
        V3 d = P3(mean) - p[i];
        const V3 n = m.HasVertexNormals() ? V3(m.m_N[int(i)]) : V3(0, 0, 0);
        d -= n * (n * d);
        q[i] = p[i] + by * d;
    }
    p.swap(q);
}

}  // namespace

ON_Mesh projectMeshToTarget(const ON_Mesh& m0, const TriangleTree& target, const ProjectToTargetSettings& P,
                            const std::function<bool(double)>& progress, ProjectMeshReport* report)
{
    auto go = [&](double f) { return !progress || progress(f); };
    ON_Mesh m(m0);
    m.DestroyTopology();
    const double reach = target.box().Diagonal().Length() * 0.25;
    const int its = std::max(1, P.iterations);
    ProjectMeshReport rep;
    double furthest = 0;
    {
        int flat = 0;
        longAndFlat(m, 6, rep.longBefore, flat);
    }
    // 2026-12-23: how far the mesh starts from its target, against its own edges. A point sent straight to where it
    // lands from several edges away lands with its neighbours wherever the target is nearest (all on one corner, along
    // one rim), and the faces between come out as fans and spikes, or without area.
    {
        const int nv = m.m_V.Count();
        std::vector<double> d(static_cast<size_t>(nv));
        forEach(nv, [&](int i) { d[size_t(i)] = target.nearest(m.Vertex(i)).distance; });
        double sum = 0;
        long edges = 0;
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            const int k = F.IsQuad() ? 4 : 3;
            for (int i = 0; i < k; ++i) sum += m.Vertex(F.vi[i]).DistanceTo(m.Vertex(F.vi[(i + 1) % k])), ++edges;
        }
        rep.edge = edges ? sum / double(edges) : 0;
        if (nv > 0) {
            std::sort(d.begin(), d.end());
            rep.startedOff = d[std::min(d.size() - 1, size_t(0.95 * double(d.size())))];
            furthest = d.back();
        }
        rep.far = rep.edge > 0 && rep.startedOff > 2 * rep.edge;
    }
    const double slideBy = 0.5 * std::clamp(P.smooth, 0.0, 1.0);
    rep.facesIn = m.m_F.Count();
    // The edge even triangles are made at: the mesh's own, made shorter as the mesh's area shrinks on its way (a ball
    // is larger than what it wraps), so it has about as many faces after as before.
    auto areaOf = [](const ON_Mesh& x) {
        double a = 0;
        for (int f = 0; f < x.m_F.Count(); ++f) {
            const ON_MeshFace& F = x.m_F[f];
            const ON_3dPoint p0 = x.Vertex(F.vi[0]), p1 = x.Vertex(F.vi[1]), p2 = x.Vertex(F.vi[2]);
            a += 0.5 * ON_CrossProduct(p1 - p0, p2 - p0).Length();
            if (F.IsQuad()) a += 0.5 * ON_CrossProduct(p2 - p0, x.Vertex(F.vi[3]) - p0).Length();
        }
        return a;
    };
    const double area0 = areaOf(m);
    double evenLength = rep.edge;
    auto lengthNow = [&](const ON_Mesh& x) {
        const double a = areaOf(x);
        return area0 > 0 && a > 0 ? rep.edge * std::sqrt(std::min(1.0, a / area0)) : rep.edge;
    };
    // Even triangles again once the mesh lies on the target (see ProjectToTargetSettings::remesh).
    bool cancelledEven = false;
    auto evenOut = [&](double from, double to) {
        bool quads = false;
        for (int f = 0; f < m.m_F.Count() && !quads; ++f) quads = m.m_F[f].IsQuad();
        const bool wanted = P.remesh > 0 || (P.remesh == 0 && rep.far && !quads);
        if (!wanted || rep.edge <= 0 || m.m_F.Count() == 0) return;
        int flat = 0;
        longAndFlat(m, 6, rep.longLanded, flat);
        ON_Mesh in(m);
        if (quads) in.ConvertQuadsToTriangles();
        in.DestroyTopology();
        weldMesh(in, 180, 0);
        in.CullDegenerateFaces();
        in.Compact();
        in.DestroyTopology();
        IsoRemeshSettings is;
        is.length = evenLength = rep.far ? lengthNow(in) : rep.edge;
        is.rounds = 6;
        is.project = [&target](const ON_3dPoint& q) {
            const auto n = target.nearest(q);
            return n.triangle >= 0 ? n.point : q;
        };
        ON_Mesh even = isotropicRemesh(in, is, [&](double x) { return go(from + (to - from) * x); });
        if (even.m_F.Count() == 0) {
            cancelledEven = true;
            return;
        }
        even.DestroyTopology();
        m = std::move(even);
        rep.remeshed = true;
    };
    if (rep.far) {
        // Brought to the target the way a balloon is let down onto it: each step every point moves along its own
        // normal only, towards where that normal meets the target (the nearer way; where it meets nothing within
        // reach, by the part of its way to the nearest point that lies along the normal), and by no more than half an
        // edge; then the points slide along the mesh towards their neighbours. What gathers points is going sideways
        // (everything outside a corner has that corner as its nearest point, everything beside a rim that rim), so
        // nothing goes sideways until the mesh is within a quarter of an edge of the target: then every point lands
        // the way asked, with less than an edge to go. The slide is at least a quarter here, whatever Smooth says.
        //
        // A mesh that may be remeshed (see ProjectToTargetSettings::remesh) is made of even triangles again every few
        // steps on the way, where it is (not put on anything): a ball round a bust has to stretch over the shoulders
        // and shrink over the head, and faces left to stretch for sixty steps lie over each other by the time they
        // land.
        bool quads = false;
        for (int f = 0; f < m.m_F.Count() && !quads; ++f) quads = m.m_F[f].IsQuad();
        const bool onTheWay = P.remesh > 0 || (P.remesh == 0 && !quads);
        if (onTheWay && quads) m.ConvertQuadsToTriangles();
        std::vector<std::vector<int>> nb = neighboursOnce(m);
        int nv = m.m_V.Count();
        std::vector<P3> p(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) p[size_t(i)] = m.Vertex(i);
        double step = 0.5 * rep.edge;
        int most = std::min(800, int(std::ceil(furthest / step)) + 24);
        const double by = std::max(slideBy, 0.25);
        const int after = 12;  // rounds on the target afterwards: slide, land
        const int every = 6;   // steps between two evenings-out on the way
        std::vector<double> along;
        for (int k = 0; k < most; ++k) {
            setPoints(m, p);
            along.assign(static_cast<size_t>(nv), 0);
            forEach(nv, [&](int i) {
                const V3 n = m.HasVertexNormals() ? V3(m.m_N[i]) : V3(0, 0, 0);
                double t = 0;
                if (n.Length() > 0 && target.ray(p[size_t(i)], n, t, nullptr, true) && std::abs(t) <= reach) along[size_t(i)] = t;
                else along[size_t(i)] = n * (landing(target, p[size_t(i)], n, false, reach) - p[size_t(i)]);
            });
            int still = 0;
            double toGo = 0;
            for (int i = 0; i < nv; ++i) {
                const V3 n = m.HasVertexNormals() ? V3(m.m_N[i]) : V3(0, 0, 0);
                if (std::abs(along[size_t(i)]) > 0.5 * step) ++still;
                toGo = std::max(toGo, std::abs(along[size_t(i)]) - step);
                p[size_t(i)] += n * std::clamp(along[size_t(i)], -step, step);
            }
            rep.steps = k + 1;
            setPoints(m, p);
            for (int sweep = 0; sweep < 2; ++sweep) slide(m, nb, p, by);
            if (!go(0.7 * (k + 1.0) / most / its)) return ON_Mesh();
            const bool arrived = still <= nv / 500;  // all but one in five hundred within a quarter of an edge
            if (onTheWay && (arrived || (k + 1) % every == 0)) {
                for (int i = 0; i < nv; ++i) m.SetVertex(i, p[size_t(i)]);
                m.DestroyTopology();
                weldMesh(m, 180, 0);
                m.CullDegenerateFaces();
                m.Compact();
                m.DestroyTopology();
                IsoRemeshSettings is;
                is.length = evenLength = lengthNow(m);
                is.rounds = 1;
                ON_Mesh even = isotropicRemesh(m, is);
                if (even.m_F.Count() > 0) {
                    even.DestroyTopology();
                    m = std::move(even);
                    rep.remeshed = true;
                    // Shorter edges, shorter steps (half an edge still), and as many more of them as the way left needs.
                    step = 0.5 * evenLength;
                    most = std::min(800, std::max(most, k + 1 + int(std::ceil(std::max(toGo, 0.0) / step)) + 24));
                    nb = neighboursOnce(m);
                    nv = m.m_V.Count();
                    p.resize(static_cast<size_t>(nv));
                    for (int i = 0; i < nv; ++i) p[size_t(i)] = m.Vertex(i);
                }
            }
            if (arrived) break;
        }
        for (int r = 0; r < after; ++r) {
            setPoints(m, p);
            if (r > 0) slide(m, nb, p, by);
            // The first landing the way asked; on the target after it, the nearest point (along the normal a point
            // slid off a rim would fly across).
            forEach(nv, [&](int i) {
                const V3 n = m.HasVertexNormals() ? V3(m.m_N[i]) : V3(0, 0, 0);
                p[size_t(i)] = landing(target, p[size_t(i)], n, r == 0 && P.alongNormal, reach);
            });
            if (!go((0.7 + 0.2 * (r + 1.0) / after) / its)) return ON_Mesh();
        }
        for (int i = 0; i < nv; ++i) m.SetVertex(i, p[size_t(i)]);
        evenOut(0.9 / its, 1.0 / its);
        if (cancelledEven) return ON_Mesh();
    }
    for (int it = rep.far ? 1 : 0; it < its; ++it) {
        if (it > 0) m = splitMeshFaces(m);
        const int nv = m.m_V.Count();
        std::vector<std::vector<int>> nb(static_cast<size_t>(nv));
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            const int k = F.IsQuad() ? 4 : 3;
            for (int i = 0; i < k; ++i) nb[size_t(F.vi[i])].push_back(F.vi[(i + 1) % k]), nb[size_t(F.vi[(i + 1) % k])].push_back(F.vi[i]);
        }
        for (int r = 0; r < 3; ++r) {
            m.ComputeVertexNormals();
            std::vector<P3> p(static_cast<size_t>(nv));
            forEach(nv, [&](int i) {
                P3 q = m.Vertex(i);
                const V3 n = m.HasVertexNormals() ? V3(m.m_N[i]) : V3(0, 0, 0);
                if (P.smooth > 0 && r > 0 && !nb[size_t(i)].empty()) {
                    V3 mean(0, 0, 0);
                    for (int j : nb[size_t(i)]) mean += V3(m.Vertex(j));
                    mean /= double(nb[size_t(i)].size());
                    V3 d = P3(mean) - q;
                    d -= n * (n * d);
                    q += slideBy * d;
                }
                p[size_t(i)] = landing(target, q, n, P.alongNormal, reach);
            });
            for (int i = 0; i < nv; ++i) m.SetVertex(i, p[size_t(i)]);
            if (!go((it + (r + 1.0) / 3) / its)) return ON_Mesh();
        }
        if (it == 0) {
            evenOut(0.95 / its, 1.0 / its);
            if (cancelledEven) return ON_Mesh();
        }
    }
    // Skins over the target's openings (see ProjectMeshReport::spans).
    if (rep.edge > 0 && m.m_F.Count() > 0) {
        const int nv = m.m_V.Count();
        const bool sameNet = !rep.remeshed && nv == m0.m_V.Count() && m.m_F.Count() == m0.m_F.Count();
        // Edges pulled across an opening: far longer than the mesh's own, their middle well off the target.
        std::vector<std::array<int, 2>> cand;
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            const int k = F.IsQuad() ? 4 : 3;
            for (int i = 0; i < k; ++i) {
                const int a = F.vi[i], b = F.vi[(i + 1) % k];
                if (a < b && m.Vertex(a).DistanceTo(m.Vertex(b)) > 2.5 * rep.edge) cand.push_back({a, b});
            }
        }
        std::vector<char> across(cand.size(), 0);
        forEach(int(cand.size()), [&](int i) {
            const P3 a = m.Vertex(cand[size_t(i)][0]), b = m.Vertex(cand[size_t(i)][1]);
            const double off = target.nearest(P3(0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z))).distance;
            across[size_t(i)] = off > 0.2 * a.DistanceTo(b) && off > 0.5 * rep.edge;
        });
        std::vector<char> onSpan(static_cast<size_t>(nv), 0);
        bool any = false;
        for (size_t i = 0; i < cand.size(); ++i)
            if (across[i]) onSpan[size_t(cand[i][0])] = onSpan[size_t(cand[i][1])] = 1, any = true;
        if (any) {
            // The faces with such an edge, gathered into places (faces sharing a point).
            std::vector<int> parent(static_cast<size_t>(nv));
            for (int i = 0; i < nv; ++i) parent[size_t(i)] = i;
            std::function<int(int)> root = [&](int x) {
                while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
                return x;
            };
            std::vector<char> spanFace(static_cast<size_t>(m.m_F.Count()), 0);
            for (int f = 0; f < m.m_F.Count(); ++f) {
                const ON_MeshFace& F = m.m_F[f];
                const int k = F.IsQuad() ? 4 : 3;
                int n = 0;
                for (int i = 0; i < k; ++i) n += onSpan[size_t(F.vi[i])];
                if (n < 2) continue;
                spanFace[size_t(f)] = 1;
                for (int i = 1; i < k; ++i) parent[size_t(root(F.vi[i]))] = root(F.vi[0]);
            }
            struct Place {
                ON_BoundingBox box;
                int faces = 0;
            };
            std::map<int, Place> places;
            for (int f = 0; f < m.m_F.Count(); ++f) {
                if (!spanFace[size_t(f)]) continue;
                const ON_MeshFace& F = m.m_F[f];
                Place& pl = places[root(F.vi[0])];
                ++pl.faces;
                const int k = F.IsQuad() ? 4 : 3;
                // Where the skin was (the same net), else where its faces lie now.
                for (int i = 0; i < k; ++i) pl.box.Set(sameNet ? m0.Vertex(F.vi[i]) : m.Vertex(F.vi[i]), pl.box.IsValid());
            }
            for (const auto& [r, pl] : places) {
                if (pl.faces < 4) continue;  // a sliver or two: not an opening
                ProjectMeshReport::Span sp;
                sp.centre = pl.box.Center();
                sp.across = pl.box.Diagonal().MaximumCoordinate();
                sp.faces = pl.faces;
                rep.spans.push_back(sp);
            }
            std::sort(rep.spans.begin(), rep.spans.end(), [](const auto& a, const auto& b) { return a.across > b.across; });
            if (sameNet && !rep.spans.empty()) {
                // The skin put back where it was, and the ring round it half way, so no face is left pulled across.
                std::vector<char> hold(static_cast<size_t>(nv), 0);
                for (int f = 0; f < m.m_F.Count(); ++f) {
                    if (!spanFace[size_t(f)] || places[root(m.m_F[f].vi[0])].faces < 4) continue;
                    const ON_MeshFace& F = m.m_F[f];
                    for (int i = 0; i < (F.IsQuad() ? 4 : 3); ++i) hold[size_t(F.vi[i])] = 2;
                }
                // The whole skin, not only its middle: from there outwards, every point that had nothing of the target
                // under it (straight in along its own normal the target is much further than sideways, or not there): it
                // could only land down the opening's wall, its faces drawn long between the cap and the wall.
                {
                    ON_Mesh was(m0);
                    was.ComputeVertexNormals();
                    std::vector<char> over(static_cast<size_t>(nv), 0);
                    forEach(nv, [&](int i) {
                        const P3 q = was.Vertex(i);
                        const V3 n = V3(was.m_N[i]);
                        if (!(n.Length() > 0)) return;
                        const double side = target.nearest(q).distance;
                        const double far = std::max(3 * side, 2 * rep.edge);
                        double tIn = 0, tOut = 0;
                        const bool in = target.ray(q, -n, tIn) && tIn <= far;
                        const bool out = target.ray(q, n, tOut) && tOut <= far;
                        over[size_t(i)] = !in && !out;
                    });
                    const std::vector<std::vector<int>> nb = neighboursOnce(m);
                    std::vector<int> queue;
                    for (int i = 0; i < nv; ++i)
                        if (hold[size_t(i)]) queue.push_back(i);
                    for (size_t h = 0; h < queue.size(); ++h)
                        for (int j : nb[size_t(queue[h])])
                            if (!hold[size_t(j)] && over[size_t(j)]) hold[size_t(j)] = 2, queue.push_back(j);
                    // The places' sizes: of the whole skin.
                    std::map<int, ON_BoundingBox> grown;
                    std::vector<int> owner(static_cast<size_t>(nv), -1);
                    for (int f = 0; f < m.m_F.Count(); ++f)
                        if (spanFace[size_t(f)] && places[root(m.m_F[f].vi[0])].faces >= 4)
                            for (int i = 0; i < (m.m_F[f].IsQuad() ? 4 : 3); ++i) owner[size_t(m.m_F[f].vi[i])] = root(m.m_F[f].vi[0]);
                    for (size_t h = 0; h < queue.size(); ++h) {
                        const int i = queue[h];
                        for (int j : nb[size_t(i)])
                            if (hold[size_t(j)] && owner[size_t(j)] < 0) owner[size_t(j)] = owner[size_t(i)];
                        if (owner[size_t(i)] >= 0) grown[owner[size_t(i)]].Set(m0.Vertex(i), grown[owner[size_t(i)]].IsValid());
                    }
                    rep.spans.clear();
                    for (const auto& [r, box] : grown) {
                        ProjectMeshReport::Span sp;
                        sp.centre = box.Center();
                        sp.across = box.Diagonal().MaximumCoordinate();
                        sp.faces = places[r].faces;
                        rep.spans.push_back(sp);
                    }
                    std::sort(rep.spans.begin(), rep.spans.end(), [](const auto& a, const auto& b) { return a.across > b.across; });
                }
                for (int ring = 0; ring < 2; ++ring) {
                    std::vector<char> next(hold);
                    for (int f = 0; f < m.m_F.Count(); ++f) {
                        const ON_MeshFace& F = m.m_F[f];
                        const int k = F.IsQuad() ? 4 : 3;
                        bool touches = false;
                        for (int i = 0; i < k; ++i) touches = touches || hold[size_t(F.vi[i])];
                        if (!touches) continue;
                        for (int i = 0; i < k; ++i)
                            if (!hold[size_t(F.vi[i])]) next[size_t(F.vi[i])] = ring == 0 ? 2 : 1;
                    }
                    hold = std::move(next);
                }
                for (int i = 0; i < nv; ++i) {
                    if (!hold[size_t(i)]) continue;
                    const P3 was = m0.Vertex(i), now = m.Vertex(i);
                    m.SetVertex(i, hold[size_t(i)] == 2 ? was : P3(0.5 * (was.x + now.x), 0.5 * (was.y + now.y), 0.5 * (was.z + now.z)));
                    ++rep.held;
                }
            }
        }
    }
    // Faces left without area (points that landed on one place: a corner of the target, or closer together than the
    // mesh's numbers tell apart): first their points are slid apart along the target a few times; what is still
    // without area then is taken out, its points made one, so what goes back is a mesh that can be stored
    // (Document::replace takes no mesh with such a face: the command used to say "Nothing was projected.").
    {
        int longOnes = 0, flat = 0;
        longAndFlat(m, 6, longOnes, flat);
        for (int round = 0; round < 6 && flat > 0; ++round) {
            const std::vector<std::vector<int>> nb = neighboursOnce(m);
            const int nv = m.m_V.Count();
            std::vector<char> at(static_cast<size_t>(nv), 0);
            for (int f = 0; f < m.m_F.Count(); ++f) {
                const ON_MeshFace& F = m.m_F[f];
                const int k = F.IsQuad() ? 4 : 3;
                bool same = false;
                double longest = 0, twice = 0;
                for (int i = 0; i < k; ++i) {
                    const ON_3fPoint a = m.m_V[F.vi[i]], b = m.m_V[F.vi[(i + 1) % k]];
                    if (a == b) same = true;
                    longest = std::max(longest, P3(a).DistanceTo(P3(b)));
                }
                for (int i = 1; i + 1 < k; ++i)
                    twice += ON_CrossProduct(P3(m.m_V[F.vi[i]]) - P3(m.m_V[F.vi[0]]), P3(m.m_V[F.vi[i + 1]]) - P3(m.m_V[F.vi[0]])).Length();
                if (same || twice <= 1e-12 * longest * longest)
                    for (int i = 0; i < k; ++i) at[size_t(F.vi[i])] = 1;
            }
            m.ComputeVertexNormals();
            std::vector<P3> p(static_cast<size_t>(nv));
            for (int i = 0; i < nv; ++i) p[size_t(i)] = m.Vertex(i);
            std::vector<P3> q(p);
            slide(m, nb, q, 0.5);
            for (int i = 0; i < nv; ++i)
                if (at[size_t(i)]) m.SetVertex(i, landing(target, q[size_t(i)], V3(0, 0, 0), false, reach));
            longAndFlat(m, 6, longOnes, flat);
        }
        if (flat > 0) {
            const int before = m.m_F.Count();
            weldMesh(m, 180, 0);
            m.CullDegenerateFaces();
            m.Compact();
            rep.collapsed = before - m.m_F.Count();
        }
    }
    m.DestroyTopology();
    rebuildMeshNormals(m);
    {
        int flat = 0;
        longAndFlat(m, 6, rep.longAfter, flat);
        rep.faces = m.m_F.Count();
    }
    if (report) *report = rep;
    return m;
}

}  // namespace dn
