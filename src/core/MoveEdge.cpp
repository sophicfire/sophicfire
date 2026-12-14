// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoveEdge.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/SurfaceTools.h"

namespace dn {

namespace {

// Newell's normal of a polygon (its length is twice the area): the way its points run round.
ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Whether two segments not sharing an end cross, in the plane square to n.
bool crossIn(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, const ON_3dVector& n)
{
    auto side = [&](const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& r) { return ON_CrossProduct(q - p, r - p) * n; };
    const double d1 = side(a, b, c), d2 = side(a, b, d), d3 = side(c, d, a), d4 = side(c, d, b);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

bool simple(const std::vector<ON_3dPoint>& p, const ON_3dVector& n)
{
    const size_t k = p.size();
    for (size_t i = 0; i < k; ++i)
        for (size_t j = i + 2; j < k; ++j) {
            if (i == 0 && j == k - 1) continue;  // neighbours round the end
            if (crossIn(p[i], p[(i + 1) % k], p[j], p[(j + 1) % k], n)) return false;
        }
    return true;
}

// The corners numbered as `wanted` lists them (joining numbers them its own way; points picked with SolidPtOn are
// kept by number). Left as it is unless each corner has its own match.
void numberCorners(ON_Brep& b, const std::vector<ON_3dPoint>& wanted, double tol)
{
    const int n = b.m_V.Count();
    if (int(wanted.size()) != n) return;
    std::vector<int> to(size_t(n), -1);  // old number -> new
    std::vector<bool> taken(size_t(n), false);
    for (int v = 0; v < n; ++v) {
        int best = -1;
        double bestD = 10 * tol;
        for (int w = 0; w < n; ++w) {
            const double d = b.m_V[v].point.DistanceTo(wanted[size_t(w)]);
            if (!taken[size_t(w)] && d <= bestD) best = w, bestD = d;
        }
        if (best < 0) return;
        to[size_t(v)] = best;
        taken[size_t(best)] = true;
    }
    struct Kept {
        ON_3dPoint point;
        ON_SimpleArray<int> ei;
        double tolerance;
    };
    std::vector<Kept> old;
    for (int v = 0; v < n; ++v) old.push_back({b.m_V[v].point, b.m_V[v].m_ei, b.m_V[v].m_tolerance});
    for (int v = 0; v < n; ++v) {
        ON_BrepVertex& nv = b.m_V[to[size_t(v)]];
        nv.point = old[size_t(v)].point;
        nv.m_ei = old[size_t(v)].ei;
        nv.m_tolerance = old[size_t(v)].tolerance;
        nv.m_vertex_index = to[size_t(v)];
    }
    for (int e = 0; e < b.m_E.Count(); ++e)
        for (int& vi : b.m_E[e].m_vi)
            if (vi >= 0) vi = to[size_t(vi)];
    for (int t = 0; t < b.m_T.Count(); ++t)
        for (int& vi : b.m_T[t].m_vi)
            if (vi >= 0) vi = to[size_t(vi)];
}

// A flat face through `p` (corners in order), facing along n.
bool flatPiece(const std::vector<ON_3dPoint>& p, const ON_3dVector& n, double tol, std::vector<std::unique_ptr<ON_Brep>>& pieces,
               std::string& why)
{
    if (!simple(p, n)) {
        why = "That is too far: a face would cross itself.";
        return false;
    }
    ON_Polyline pl;
    for (const auto& q : p) pl.Append(q);
    pl.Append(p.front());
    ON_PolylineCurve outline(pl);
    auto ps = planarSurfaces({&outline}, n, tol);
    if (ps.breps.size() != 1) {
        why = "A face could not be made again.";
        return false;
    }
    pieces.push_back(std::move(ps.breps[0]));
    return true;
}

// Four corners out of a plane: the twisted face through them (straight lines both ways).
bool twistedPiece(const std::vector<ON_3dPoint>& p, const ON_3dVector& n, std::vector<std::unique_ptr<ON_Brep>>& pieces, std::string& why)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->m_knot[0][0] = 0, s->m_knot[0][1] = 1, s->m_knot[1][0] = 0, s->m_knot[1][1] = 1;
    s->SetCV(0, 0, p[0]);
    s->SetCV(1, 0, p[1]);
    s->SetCV(1, 1, p[2]);
    s->SetCV(0, 1, p[3]);
    for (double u : {0.0, 1.0})
        for (double v : {0.0, 1.0})
            if (s->NormalAt(u, v) * n <= 0) {
                delete s;
                why = "That is too far: a face would fold over.";
                return false;
            }
    auto piece = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    if (!piece->Create(srf)) {
        delete srf;
        why = "A face could not be made again.";
        return false;
    }
    pieces.push_back(std::move(piece));
    return true;
}

// The face through `p`, which must keep facing along `facing`: flat when its corners are in a plane, twisted with four
// corners, else split: along the longest run of corners that `stayed` in the face's old plane (flat), the rest again;
// with no such run, a fan of triangles from its first corner.
bool anyPiece(const std::vector<ON_3dPoint>& p, const std::vector<bool>& stayed, const ON_3dVector& facing, double tol, bool flatOnly,
              std::vector<std::unique_ptr<ON_Brep>>& pieces, std::string& why, int depth = 0);

bool splitPieces(const std::vector<ON_3dPoint>& p, const std::vector<bool>& stayed, const ON_3dVector& facing, double tol, bool flatOnly,
                 std::vector<std::unique_ptr<ON_Brep>>& pieces, std::string& why, int depth = 0)
{
    const int k = int(p.size());
    // The longest run (round the ring) of corners that stayed.
    int bestStart = -1, bestLen = 0;
    for (int s = 0; s < k; ++s) {
        if (!stayed[size_t(s)] || stayed[size_t((s + k - 1) % k)]) continue;  // runs start after a moved corner
        int len = 0;
        while (len < k && stayed[size_t((s + len) % k)]) ++len;
        if (len > bestLen) bestStart = s, bestLen = len;
    }
    if (bestLen >= 3 && bestLen < k) {
        std::vector<ON_3dPoint> run, rest;
        std::vector<bool> restStayed;
        for (int i = 0; i < bestLen; ++i) run.push_back(p[size_t((bestStart + i) % k)]);
        const int e = (bestStart + bestLen - 1) % k;
        for (int i = 0; i < k - bestLen + 2; ++i) {
            const int vi = (e + i) % k;
            rest.push_back(p[size_t(vi)]);
            restStayed.push_back(i == 0 || i == k - bestLen + 1);  // the two ends of the split line
        }
        ON_3dVector nr = newell(run);
        if (!(nr * facing > 0)) {
            why = "That is too far: a face would fold over.";
            return false;
        }
        nr.Unitize();
        if (!flatPiece(run, nr, tol, pieces, why)) return false;
        return anyPiece(rest, restStayed, facing, tol, flatOnly, pieces, why, depth + 1);
    }
    // No run to keep: triangles fanned from the first corner.
    for (int i = 1; i + 1 < k; ++i) {
        const std::vector<ON_3dPoint> t{p[0], p[size_t(i)], p[size_t(i + 1)]};
        ON_3dVector nt = newell(t);
        if (!(nt.Length() > 0) || nt * facing < -1e-9 * nt.Length() * facing.Length()) {  // square to it is fine
            why = "That is too far: a face would fold over.";
            return false;
        }
        nt.Unitize();
        if (!flatPiece(t, nt, tol, pieces, why)) return false;
    }
    return true;
}

bool anyPiece(const std::vector<ON_3dPoint>& p, const std::vector<bool>& stayed, const ON_3dVector& facing, double tol, bool flatOnly,
              std::vector<std::unique_ptr<ON_Brep>>& pieces, std::string& why, int depth)
{
    ON_3dVector n = newell(p);
    // A corner that sat in the middle of a straight edge and moved out of the face makes a piece square to it (in the
    // neighbouring face's plane): that is fine; turned back is not.
    if (!(n.Length() > 0) || n * facing < -1e-9 * n.Length() * facing.Length()) {
        why = "That is too far: a face would fold over.";
        return false;
    }
    n.Unitize();
    ON_3dPoint centre(0, 0, 0);
    for (const auto& q : p) centre += q;
    centre /= double(p.size());
    double off = 0;
    for (const auto& q : p) off = std::max(off, std::abs((q - centre) * n));
    if (off <= tol || p.size() == 3) return flatPiece(p, n, tol, pieces, why);
    if (p.size() == 4 && !flatOnly) return twistedPiece(p, n, pieces, why);
    if (depth > 8) {
        why = "A face could not be made again.";
        return false;
    }
    return splitPieces(p, stayed, facing, tol, flatOnly, pieces, why, depth);
}

}  // namespace

bool flatSolid(const ON_Brep& b, double tol, std::string* why)
{
    auto no = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (b.m_F.Count() < 2 || !b.IsSolid()) return no("This works on closed solids.");
    // Flat faces, and the twisted four-cornered faces moving corners makes (straight lines both ways).
    auto twistedQuad = [](const ON_Surface* s) {
        const auto* n = ON_NurbsSurface::Cast(s);
        return n && n->Degree(0) == 1 && n->Degree(1) == 1 && n->CVCount(0) == 2 && n->CVCount(1) == 2;
    };
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_Surface* s = b.m_F[f].SurfaceOf();
        if (!s || !(s->IsPlanar(nullptr, tol) || twistedQuad(s)))
            return no("This works on solids made of flat faces with straight edges (this one has a curved face).");
    }
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (!b.m_E[e].IsLinear(tol)) return no("This works on solids made of flat faces with straight edges (this one has a curved edge).");
    return true;
}

MoveEdgesResult moveEdges(const ON_Brep& b, const std::vector<int>& edges, const ON_3dVector& move, double tol)
{
    if (edges.empty()) return {nullptr, "No edges to move."};
    std::vector<ON_3dPoint> corners;
    for (int v = 0; v < b.m_V.Count(); ++v) corners.push_back(b.m_V[v].point);
    std::set<int> moved;
    for (int e : edges)
        if (e >= 0 && e < b.m_E.Count()) moved.insert({b.m_E[e].m_vi[0], b.m_E[e].m_vi[1]});
    for (int vi : moved)
        if (vi >= 0) corners[size_t(vi)] += move;
    return moveCorners(b, corners, tol);
}

MoveEdgesResult moveFaceCorners(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& move, double tol)
{
    if (faces.empty()) return {nullptr, "No faces to move."};
    std::vector<ON_3dPoint> corners;
    for (int v = 0; v < b.m_V.Count(); ++v) corners.push_back(b.m_V[v].point);
    std::set<int> moved;
    for (int f : faces) {
        if (f < 0 || f >= b.m_F.Count()) continue;
        const ON_BrepFace& face = b.m_F[f];
        for (int li = 0; li < face.LoopCount(); ++li)
            for (int t = 0; t < face.Loop(li)->TrimCount(); ++t)
                if (const int vi = face.Loop(li)->Trim(t)->m_vi[0]; vi >= 0) moved.insert(vi);
    }
    for (int vi : moved) corners[size_t(vi)] += move;
    return moveCorners(b, corners, tol);
}

MoveEdgesResult moveCorners(const ON_Brep& b, const std::vector<ON_3dPoint>& corners, double tol, bool flatOnly)
{
    MoveEdgesResult out;
    if (!flatSolid(b, tol, &out.why)) return out;
    if (int(corners.size()) != b.m_V.Count()) {
        out.why = "The corners do not match the solid.";
        return out;
    }
    std::set<int> moved;
    for (int v = 0; v < b.m_V.Count(); ++v)
        if (corners[size_t(v)].DistanceTo(b.m_V[v].point) > 0) moved.insert(v);
    auto at = [&](int vi) { return corners[size_t(vi)]; };
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BrepFace& face = b.m_F[f];
        std::vector<int> ring;
        bool touched = false;
        for (int li = 0; li < face.LoopCount(); ++li) {
            const ON_BrepLoop* loop = face.Loop(li);
            for (int t = 0; t < loop->TrimCount(); ++t) {
                const int vi = loop->Trim(t)->m_vi[0];
                if (vi < 0) continue;
                if (moved.count(vi)) touched = true;
                if (li == 0) ring.push_back(vi);
            }
        }
        if (!touched) {
            // Made again from its corners too when it has no hole: then every edge is the straight line between its
            // corners, as on the faces made new, and they join. A face as another kernel made it (OCCT's chamfers:
            // flat, degree 2 one way) has edges a little off that line, and the solid would not close up (the user,
            // 2026-12-03: a chamfered box split round, its split edge moved up).
            if (face.LoopCount() == 1 && ring.size() >= 3) {
                std::vector<ON_3dPoint> here;
                for (int vi : ring) here.push_back(b.m_V[vi].point);
                ON_3dVector n = newell(here);
                std::string why;
                if (n.Unitize() && flatPiece(here, n, tol, pieces, why)) continue;
            }
            pieces.emplace_back(b.DuplicateFace(f, false));
            continue;
        }
        if (face.LoopCount() > 1) {
            out.why = "A face with a hole would have to change; such faces are not changed yet.";
            return out;
        }
        std::vector<ON_3dPoint> before, after;
        for (int vi : ring) {
            before.push_back(b.m_V[vi].point);
            after.push_back(at(vi));
        }
        const ON_3dVector n0 = newell(before), n1 = newell(after);
        if (!(n1.Length() > tol * tol) || n0 * n1 <= 0) {
            out.why = "That is too far: a face would turn over.";
            return out;
        }
        ON_3dVector n = n1;
        n.Unitize();
        ON_3dPoint centre(0, 0, 0);
        for (const auto& p : after) centre += p;
        centre /= double(after.size());
        double off = 0;
        for (const auto& p : after) off = std::max(off, std::abs((p - centre) * n));
        if (off <= tol) {
            if (!simple(after, n)) {
                out.why = "That is too far: a face would cross itself.";
                return out;
            }
            ON_Polyline pl;
            for (const auto& q : after) pl.Append(q);
            pl.Append(after.front());
            ON_PolylineCurve outline(pl);
            auto ps = planarSurfaces({&outline}, n, tol);
            if (ps.breps.size() != 1) {
                out.why = "A face could not be made again.";
                return out;
            }
            pieces.push_back(std::move(ps.breps[0]));
            continue;
        }
        if (after.size() == 4 && !flatOnly) {
            if (!twistedPiece(after, n, pieces, out.why)) return out;
            continue;
        }
        // More than four corners out of a plane (a fold line drawn slanted across a face splits its neighbours' edges, so
        // they get a fifth corner): the corners that stayed are still in the face's old plane, so the face is split
        // along a straight line between the two ends of the longest run of them: that run stays a flat face, the rest
        // (the corners that moved and the two ends) becomes its own face, flat, twisted (four corners) or split again.
        std::vector<bool> stayed;
        for (int vi : ring) stayed.push_back(!moved.count(vi));
        if (!splitPieces(after, stayed, n0, tol, flatOnly, pieces, out.why)) return out;
    }
    std::vector<const ON_Brep*> ptrs;
    for (const auto& p : pieces) ptrs.push_back(p.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (j.breps.size() != 1 || j.used[0].size() != ptrs.size() || !j.breps[0]->IsSolid()) {
        out.why = "The solid would not close up again.";
        return out;
    }
    std::unique_ptr<ON_Brep> r = std::move(j.breps[0]);
    if (r->SolidOrientation() == -1) r->Flip();
    if (!(meshVolume(*r) > 0)) {
        out.why = "That is too far: the solid would turn inside out.";
        return out;
    }
    numberCorners(*r, corners, tol);
    out.brep = std::move(r);
    return out;
}

}  // namespace dn
