// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ProjectToTarget (docs/commands/remesh_retopo.md). See ProjectToTarget.h.
#include "core/ProjectToTarget.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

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

ON_Mesh projectMeshToTarget(const ON_Mesh& m0, const TriangleTree& target, const ProjectToTargetSettings& P,
                            const std::function<bool(double)>& progress)
{
    auto go = [&](double f) { return !progress || progress(f); };
    ON_Mesh m(m0);
    m.DestroyTopology();
    const double reach = target.box().Diagonal().Length() * 0.25;
    const int its = std::max(1, P.iterations);
    for (int it = 0; it < its; ++it) {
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
            for (int i = 0; i < nv; ++i) {
                P3 q = m.Vertex(i);
                const V3 n = m.HasVertexNormals() ? V3(m.m_N[i]) : V3(0, 0, 0);
                if (P.smooth > 0 && r > 0 && !nb[size_t(i)].empty()) {
                    V3 mean(0, 0, 0);
                    for (int j : nb[size_t(i)]) mean += V3(m.Vertex(j));
                    mean /= double(nb[size_t(i)].size());
                    V3 d = P3(mean) - q;
                    d -= n * (n * d);
                    q += 0.5 * std::clamp(P.smooth, 0.0, 1.0) * d;
                }
                p[size_t(i)] = landing(target, q, n, P.alongNormal, reach);
            }
            for (int i = 0; i < nv; ++i) m.SetVertex(i, p[size_t(i)]);
            if (!go((it + (r + 1.0) / 3) / its)) return ON_Mesh();
        }
    }
    m.DestroyTopology();
    rebuildMeshNormals(m);
    return m;
}

}  // namespace dn
