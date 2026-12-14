// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MergeFaces.h"

#include <functional>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace dn {

namespace {

using CurvePtr = std::unique_ptr<ON_Curve>;

// The plane of a planar face, its normal pointing out of the face's front.
bool frontPlane(const ON_BrepFace& f, double tol, ON_Plane& out)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !s->IsPlanar(&out, tol)) return false;
    if (f.m_bRev) out.Flip();
    return true;
}

int findRoot(std::vector<int>& p, int i)
{
    while (p[size_t(i)] != i) i = p[size_t(i)] = p[size_t(p[size_t(i)])];
    return i;
}

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// A run of boundary pieces taken as one: the original trims along it, walked in the face's front
// direction (counterclockwise round the face seen from its front).
struct Run {
    std::vector<int> trims;  // original trim indices
    int from = -1, to = -1;  // original vertices at its ends (walk direction)
    bool singular = false;
};

}  // namespace

namespace {
MergeFacesResult mergeWhere(const ON_Brep& b, double tol, const std::function<bool(int, int)>& allowed);
}  // namespace

MergeFacesResult mergeCoplanarFaces(const ON_Brep& b, double tol, int onlyA, int onlyB)
{
    return mergeWhere(b, tol, [&](int f, int g) { return onlyA < 0 || (f == onlyA && g == onlyB) || (f == onlyB && g == onlyA); });
}

MergeFacesResult mergeCoplanarFaces(const ON_Brep& b, double tol, const std::vector<std::pair<int, int>>& pairs)
{
    return mergeWhere(b, tol, [&](int f, int g) {
        for (const auto& [x, y] : pairs)
            if ((f == x && g == y) || (f == y && g == x)) return true;
        return false;
    });
}

namespace {
MergeFacesResult mergeWhere(const ON_Brep& b, double tol, const std::function<bool(int, int)>& allowed)
{
    MergeFacesResult out;
    const int nf = b.m_F.Count();
    std::vector<ON_Plane> planes(static_cast<size_t>(nf));
    std::vector<bool> planar(size_t(nf), false);
    for (int i = 0; i < nf; ++i) planar[size_t(i)] = frontPlane(b.m_F[i], tol, planes[size_t(i)]);

    // Groups: faces joined across shared edges when both lie in one plane, facing the same way.
    std::vector<int> parent(static_cast<size_t>(nf));
    std::iota(parent.begin(), parent.end(), 0);
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.TrimCount() != 2) continue;
        const int f = e.Trim(0)->FaceIndexOf(), g = e.Trim(1)->FaceIndexOf();
        if (f == g || f < 0 || g < 0 || !planar[size_t(f)] || !planar[size_t(g)]) continue;
        if (!allowed(f, g)) continue;
        const ON_Plane &pf = planes[size_t(f)], &pg = planes[size_t(g)];
        if (pf.zaxis * pg.zaxis < 1 - 1e-9 || std::abs(pf.DistanceTo(pg.origin)) > tol) continue;
        parent[size_t(findRoot(parent, f))] = findRoot(parent, g);
    }
    std::vector<int> group(static_cast<size_t>(nf));
    std::map<int, std::vector<int>> members;
    for (int i = 0; i < nf; ++i) members[group[size_t(i)] = findRoot(parent, i)].push_back(i);
    for (const auto& [g, fs] : members) out.merged += int(fs.size()) - 1;
    if (out.merged == 0) return out;

    // Edges that stay: all but those between two faces of one group.
    std::vector<bool> keep(size_t(b.m_E.Count()), true);
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.TrimCount() != 2) continue;
        const int f = e.Trim(0)->FaceIndexOf(), g = e.Trim(1)->FaceIndexOf();
        if (f != g && group[size_t(f)] == group[size_t(g)]) keep[size_t(ei)] = false;
    }
    std::vector<int> valence(size_t(b.m_V.Count()), 0);
    for (int ei = 0; ei < b.m_E.Count(); ++ei)
        if (keep[size_t(ei)]) {
            ++valence[size_t(b.m_E[ei].m_vi[0])];
            ++valence[size_t(b.m_E[ei].m_vi[1])];
        }
    // Whether a straight edge may be joined with its neighbour: every face along it is planar.
    auto straightAmongPlanes = [&](int ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (!e.EdgeCurveOf() || !e.EdgeCurveOf()->IsLinear(tol)) return false;
        for (int k = 0; k < e.TrimCount(); ++k)
            if (!planar[size_t(e.Trim(k)->FaceIndexOf())]) return false;
        return true;
    };
    // A trim walked in its face's front direction: its vertices that way round.
    auto walkFrom = [&](const ON_BrepTrim& t) { return t.Face()->m_bRev ? t.m_vi[1] : t.m_vi[0]; };
    auto walkTo = [&](const ON_BrepTrim& t) { return t.Face()->m_bRev ? t.m_vi[0] : t.m_vi[1]; };

    auto nb = std::make_unique<ON_Brep>();
    std::vector<int> newVertex(size_t(b.m_V.Count()), -1);
    auto vertex = [&](int vi) {
        if (newVertex[size_t(vi)] < 0) newVertex[size_t(vi)] = nb->NewVertex(b.m_V[vi].point, tol).m_vertex_index;
        return newVertex[size_t(vi)];
    };
    // New edges, one per run of original edges (the same run is met from both sides).
    struct NewEdge {
        int index;
        int from;  // original vertex it starts at
    };
    std::map<std::vector<int>, NewEdge> edges;
    // The new edge for a run, and whether it runs against the walk.
    auto edgeFor = [&](const Run& r, bool& against) {
        std::vector<int> key;
        for (int ti : r.trims) key.push_back(b.m_T[ti].m_ei);
        std::sort(key.begin(), key.end());
        auto it = edges.find(key);
        if (it == edges.end()) {
            int c3;
            int v0, v1;
            if (r.trims.size() == 1) {  // one original edge: as it was
                const ON_BrepEdge& e = *b.m_T[r.trims[0]].Edge();
                c3 = nb->AddEdgeCurve(e.DuplicateCurve());
                v0 = e.m_vi[0], v1 = e.m_vi[1];
            } else {  // straight edges joined: one line along the walk
                c3 = nb->AddEdgeCurve(new ON_LineCurve(b.m_V[r.from].point, b.m_V[r.to].point));
                v0 = r.from, v1 = r.to;
            }
            const int nv0 = vertex(v0), nv1 = vertex(v1);  // both made first: making one may move the others
            ON_BrepEdge& ne = nb->NewEdge(nb->m_V[nv0], nb->m_V[nv1], c3, nullptr, tol);
            it = edges.insert({key, {ne.m_edge_index, v0}}).first;
        }
        if (r.trims.size() == 1) {
            const ON_BrepTrim& t = b.m_T[r.trims[0]];
            against = t.m_bRev3d != bool(t.Face()->m_bRev);  // the walk turns the trim round when the face does
        } else {
            against = it->second.from != r.from;
        }
        return it->second.index;
    };
    // Neighbouring straight runs that go on in one line through a corner nothing else meets: one run.
    auto joinStraight = [&](std::vector<Run> runs) {
        auto lineDir = [&](const Run& r) { return unit(b.m_V[r.to].point - b.m_V[r.from].point); };
        auto joinable = [&](const Run& a, const Run& c) {
            if (a.singular || c.singular || a.to != c.from || valence[size_t(a.to)] != 2) return false;
            for (int ti : a.trims)
                if (!straightAmongPlanes(b.m_T[ti].m_ei)) return false;
            for (int ti : c.trims)
                if (!straightAmongPlanes(b.m_T[ti].m_ei)) return false;
            return ON_CrossProduct(lineDir(a), lineDir(c)).Length() < 1e-9 && lineDir(a) * lineDir(c) > 0;
        };
        bool again = true;
        while (again && runs.size() > 1) {
            again = false;
            for (size_t i = 0; i < runs.size() && runs.size() > 1; ++i) {
                const size_t j = (i + 1) % runs.size();
                if (!joinable(runs[i], runs[j])) continue;
                runs[i].trims.insert(runs[i].trims.end(), runs[j].trims.begin(), runs[j].trims.end());
                runs[i].to = runs[j].to;
                runs.erase(runs.begin() + long(j));
                again = true;
                break;
            }
        }
        return runs;
    };

    for (const auto& [g, fs] : members) {
        const ON_BrepFace& first = b.m_F[fs[0]];
        if (!planar[size_t(fs[0])]) {
            // A curved face: copied as it is (nothing next to it changes its edges).
            const int si = nb->AddSurface(first.SurfaceOf()->DuplicateSurface());
            ON_BrepFace& nf2 = nb->NewFace(si);
            nf2.m_bRev = first.m_bRev;
            const int fi = nf2.m_face_index;
            for (int li = 0; li < first.LoopCount(); ++li) {
                const ON_BrepLoop& l = *first.Loop(li);
                ON_BrepLoop& nl = nb->NewLoop(l.m_type, nb->m_F[fi]);
                const int nli = nl.m_loop_index;
                for (int k = 0; k < l.TrimCount(); ++k) {
                    const ON_BrepTrim& t = *l.Trim(k);
                    const int c2 = nb->AddTrimCurve(t.DuplicateCurve());
                    if (!t.Edge()) {
                        const int nv = vertex(t.m_vi[0]);
                        nb->NewSingularTrim(nb->m_V[nv], nb->m_L[nli], t.m_iso, c2);
                        continue;
                    }
                    Run r;
                    r.trims = {t.m_trim_index};
                    r.from = t.m_vi[0];
                    r.to = t.m_vi[1];
                    bool against = false;
                    const int ne = edgeFor(r, against);
                    nb->NewTrim(nb->m_E[ne], t.m_bRev3d, nb->m_L[nli], c2);
                }
            }
            continue;
        }
        // A planar group: one face on its plane, bounded by the group's outer edges walked round.
        const ON_Plane plane = planes[size_t(fs[0])];
        std::vector<int> boundary;  // original trims
        for (int f : fs)
            for (int li = 0; li < b.m_F[f].LoopCount(); ++li) {
                const ON_BrepLoop& l = *b.m_F[f].Loop(li);
                for (int k = 0; k < l.TrimCount(); ++k) {
                    const ON_BrepTrim& t = *l.Trim(k);
                    if (t.m_ei >= 0 && keep[size_t(t.m_ei)]) boundary.push_back(t.m_trim_index);
                }
            }
        std::vector<bool> used(boundary.size(), false);
        std::vector<std::vector<Run>> loops;
        for (size_t s0 = 0; s0 < boundary.size(); ++s0) {
            if (used[s0]) continue;
            std::vector<Run> loop;
            size_t cur = s0;
            for (size_t guard = 0; guard <= boundary.size(); ++guard) {
                used[cur] = true;
                const ON_BrepTrim& t = b.m_T[boundary[cur]];
                Run r;
                r.trims = {t.m_trim_index};
                r.from = walkFrom(t);
                r.to = walkTo(t);
                loop.push_back(r);
                if (r.to == loop.front().from && loop.size() > 1) break;
                if (r.to == r.from) break;  // a closed edge on its own (a circle)
                size_t next = boundary.size();
                for (size_t k = 0; k < boundary.size(); ++k)
                    if (!used[k] && walkFrom(b.m_T[boundary[k]]) == r.to) {
                        next = k;
                        break;
                    }
                if (next == boundary.size()) break;
                cur = next;
            }
            loops.push_back(joinStraight(std::move(loop)));
        }
        // Trims in the plane's own (x, y): the walk's curves dropped onto it.
        auto toPlane = [&](const ON_3dPoint& p) {
            const ON_3dVector v = p - plane.origin;
            return ON_3dPoint(v * plane.xaxis, v * plane.yaxis, 0);
        };
        ON_Xform toXY;
        toXY.ChangeBasis(ON_xy_plane, plane);
        auto trimCurve = [&](const Run& r) -> CurvePtr {
            if (r.trims.size() > 1) return std::make_unique<ON_LineCurve>(toPlane(b.m_V[r.from].point), toPlane(b.m_V[r.to].point));
            const ON_BrepTrim& t = b.m_T[r.trims[0]];
            CurvePtr c(t.Edge()->DuplicateCurve());
            const bool against = t.m_bRev3d != bool(t.Face()->m_bRev);
            if (against) c->Reverse();
            if (const auto* l = ON_LineCurve::Cast(c.get())) return std::make_unique<ON_LineCurve>(toPlane(l->m_line.from), toPlane(l->m_line.to));
            auto nc = std::make_unique<ON_NurbsCurve>();
            if (!c->GetNurbForm(*nc)) return nullptr;
            nc->Transform(toXY);
            for (int i = 0; i < nc->CVCount(); ++i) {  // exactly in the plane
                ON_4dPoint cv;
                nc->GetCV(i, cv);
                cv.z = 0;
                nc->SetCV(i, cv);
            }
            nc->ChangeDimension(2);
            return nc;
        };
        struct Built {
            std::vector<CurvePtr> c2;
            double area = 0;
        };
        std::vector<Built> built(loops.size());
        ON_BoundingBox box;
        for (size_t li = 0; li < loops.size(); ++li) {
            std::vector<ON_2dPoint> poly;
            for (const Run& r : loops[li]) {
                CurvePtr c = trimCurve(r);
                if (!c) return MergeFacesResult{nullptr, out.merged};
                for (int k = 0; k < 16; ++k) {
                    const ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(k / 16.0));
                    poly.push_back(ON_2dPoint(q.x, q.y));
                    box.Set(ON_3dPoint(q.x, q.y, 0), true);
                }
                built[li].c2.push_back(std::move(c));
            }
            // Neighbouring edges meet only within tolerance: each trim starts exactly where the one before ends.
            auto& cs = built[li].c2;
            for (size_t k = 0; k < cs.size(); ++k) {
                const ON_3dPoint end = cs[(k + cs.size() - 1) % cs.size()]->PointAtEnd();
                if (cs.size() > 1 || !cs[k]->IsClosed()) cs[k]->SetStartPoint(end);
            }
            for (size_t i = 0; i < poly.size(); ++i)
                built[li].area += 0.5 * (poly[i].x * poly[(i + 1) % poly.size()].y - poly[(i + 1) % poly.size()].x * poly[i].y);
        }
        auto ps = std::make_unique<ON_PlaneSurface>(plane);
        const double pad = 0.01 * (box.Diagonal().Length() + 1);
        ps->SetExtents(0, ON_Interval(box.m_min.x - pad, box.m_max.x + pad), true);
        ps->SetExtents(1, ON_Interval(box.m_min.y - pad, box.m_max.y + pad), true);
        const int si = nb->AddSurface(ps.release());
        ON_BrepFace& nf3 = nb->NewFace(si);
        nf3.m_bRev = false;
        const int fi = nf3.m_face_index;
        // The outer loop first (counterclockwise: the largest positive area), then the holes.
        std::vector<size_t> order(loops.size());
        std::iota(order.begin(), order.end(), size_t(0));
        std::sort(order.begin(), order.end(), [&](size_t a, size_t c) { return built[a].area > built[c].area; });
        for (size_t oi = 0; oi < order.size(); ++oi) {
            const size_t li = order[oi];
            ON_BrepLoop& nl = nb->NewLoop(oi == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, nb->m_F[fi]);
            const int nli = nl.m_loop_index;
            for (size_t k = 0; k < loops[li].size(); ++k) {
                bool against = false;
                const int ne = edgeFor(loops[li][k], against);
                const int c2 = nb->AddTrimCurve(built[li].c2[k].release());
                nb->NewTrim(nb->m_E[ne], against, nb->m_L[nli], c2);
            }
        }
    }
    nb->SetTrimIsoFlags();
    nb->SetTrimTypeFlags();
    for (int i = 0; i < nb->m_E.Count(); ++i) nb->m_E[i].m_tolerance = tol;
    for (int i = 0; i < nb->m_V.Count(); ++i) nb->m_V[i].m_tolerance = tol;
    for (int i = 0; i < nb->m_T.Count(); ++i) nb->m_T[i].m_tolerance[0] = nb->m_T[i].m_tolerance[1] = 0;
    for (int i = 0; i < nb->m_F.Count(); ++i) nb->SetTrimBoundingBoxes(nb->m_F[i], true);
    if (!nb->IsValid()) return MergeFacesResult{nullptr, out.merged};
    if (b.IsSolid() && nb->IsSolid()) nb->SetSolidOrientationForExperts(1);
    out.brep = std::move(nb);
    return out;
}

}  // namespace

}  // namespace dn
