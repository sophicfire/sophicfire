// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Untrim.h"

#include <algorithm>
#include <deque>
#include <set>

#include "core/CurveTools.h"

namespace dn {

namespace {

bool onSurfaceSide(const ON_BrepTrim& t)
{
    return t.m_iso == ON_Surface::W_iso || t.m_iso == ON_Surface::S_iso || t.m_iso == ON_Surface::E_iso ||
           t.m_iso == ON_Surface::N_iso;
}

bool outerIsNatural(const ON_BrepFace& f)
{
    const ON_BrepLoop* outer = f.OuterLoop();
    if (!outer) return true;
    for (int i = 0; i < outer->TrimCount(); ++i)
        if (const ON_BrepTrim* t = outer->Trim(i); t && t->m_type != ON_BrepTrim::singular && !onSurfaceSide(*t)) return false;
    return true;
}

// A loop's edges joined into one curve.
std::unique_ptr<ON_Curve> loopCurve(const ON_BrepLoop& L, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (int i = 0; i < L.TrimCount(); ++i) {
        const ON_BrepTrim* t = L.Trim(i);
        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
        if (!e) continue;
        std::unique_ptr<ON_Curve> c(e->DuplicateCurve());
        if (t->m_bRev3d) c->Reverse();
        parts.push_back(std::move(c));
    }
    if (parts.empty()) return nullptr;
    if (parts.size() == 1) return std::move(parts[0]);
    std::vector<const ON_Curve*> ptrs;
    for (const auto& p : parts) ptrs.push_back(p.get());
    JoinResult j = joinCurves(ptrs, 10 * tol);
    if (j.curves.size() == 1) return std::move(j.curves[0]);
    return std::move(parts[0]);
}

// Face f rebuilt on its surface: the surface's own outer boundary, and copies of the hole loops given.
std::unique_ptr<ON_Brep> faceOnSurface(const ON_BrepFace& f, const std::vector<const ON_BrepLoop*>& holes, double tol)
{
    const ON_Surface* srf = f.SurfaceOf();
    if (!srf) return nullptr;
    auto r = std::make_unique<ON_Brep>();
    const int si = r->AddSurface(srf->DuplicateSurface());
    const int fi = r->NewFace(si).m_face_index;
    r->m_F[fi].m_bRev = f.m_bRev;
    if (!r->NewOuterLoop(fi)) return nullptr;
    for (const ON_BrepLoop* L : holes) {
        const int li = r->NewLoop(ON_BrepLoop::inner, r->m_F[fi]).m_loop_index;
        const int n = L->TrimCount();
        std::vector<int> vs;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint uv = L->Trim(i)->PointAtStart();
            vs.push_back(r->NewVertex(srf->PointAt(uv.x, uv.y), 0.0).m_vertex_index);
        }
        for (int i = 0; i < n; ++i) {
            const ON_BrepTrim* t = L->Trim(i);
            const ON_BrepEdge* e = t->Edge();
            if (!e || !t->TrimCurveOf()) return nullptr;
            std::unique_ptr<ON_Curve> c3(e->DuplicateCurve());
            if (t->m_bRev3d) c3->Reverse();
            const int c3i = r->AddEdgeCurve(c3.release());
            const int c2i = r->AddTrimCurve(t->TrimCurveOf()->DuplicateCurve());
            ON_BrepEdge& ne = r->NewEdge(r->m_V[vs[size_t(i)]], r->m_V[vs[size_t((i + 1) % n)]], c3i);
            ne.m_tolerance = std::max(e->m_tolerance, 0.0);
            ON_BrepTrim& nt = r->NewTrim(ne, false, r->m_L[li], c2i);
            nt.m_type = ON_BrepTrim::boundary;
            nt.m_tolerance[0] = t->m_tolerance[0];
            nt.m_tolerance[1] = t->m_tolerance[1];
        }
    }
    r->SetTrimIsoFlags();
    r->SetTrimTypeFlags(false)  /* recomputed: trims that lost their mate are boundary now */;
    if (!r->IsValid()) return nullptr;
    (void)tol;
    return r;
}

std::vector<const ON_BrepLoop*> holesOf(const ON_BrepFace& f, int except = -1)
{
    std::vector<const ON_BrepLoop*> out;
    for (int i = 0; i < f.LoopCount(); ++i)
        if (const ON_BrepLoop* L = f.Loop(i); L && L->m_type == ON_BrepLoop::inner && L->m_loop_index != except) out.push_back(L);
    return out;
}

}  // namespace

HoleLining holeLining(const ON_Brep& b, int loop)
{
    HoleLining out;
    const ON_BrepLoop& L = b.m_L[loop];
    const int face = L.m_fi;
    std::set<int> walls;
    std::set<int> fill{loop};
    std::deque<int> todo;
    bool bad = false;
    auto across = [&](const ON_BrepLoop& from, int fromFace) {
        for (int i = 0; i < from.TrimCount(); ++i) {
            const ON_BrepTrim* t = from.Trim(i);
            const ON_BrepEdge* e = t ? t->Edge() : nullptr;
            if (!e) continue;
            for (int k = 0; k < e->TrimCount(); ++k) {
                const ON_BrepTrim* o = e->Trim(k);
                if (!o || o == t) continue;
                const int of = o->FaceIndexOf();
                const ON_BrepLoop* ol = o->Loop();
                if (of == fromFace || walls.count(of) || !ol) continue;
                if (fill.count(ol->m_loop_index)) continue;
                if (ol->m_type == ON_BrepLoop::inner) {
                    fill.insert(ol->m_loop_index);  // the hole comes out through this face
                } else if (of == face) {
                    bad = true;  // lining that runs back to the face's own outline: not a hole
                } else {
                    walls.insert(of);
                    todo.push_back(of);
                }
            }
        }
    };
    across(L, face);
    while (!todo.empty() && !bad) {
        const int w = todo.front();
        todo.pop_front();
        for (int li = 0; li < b.m_F[w].LoopCount(); ++li) across(*b.m_F[w].Loop(li), w);
        if (int(walls.size()) >= b.m_F.Count() - 1) bad = true;
    }
    out.ok = !bad;
    out.walls.assign(walls.begin(), walls.end());
    out.loops.assign(fill.begin(), fill.end());
    return out;
}

namespace {

// A hole filled: the loop taken off, with the faces lining it and the loops where they come out (see the header).
UntrimResult fillHole(const ON_Brep& b, int loop, double tol)
{
    UntrimResult r;
    const ON_BrepLoop& L = b.m_L[loop];
    const HoleLining lining = holeLining(b, loop);
    const bool bad = !lining.ok;
    const std::vector<int>& walls = lining.walls;
    const std::vector<int>& fill = lining.loops;
    if (bad) {
        r.why = "That loop is not a hole that can be filled (what lines it joins the rest of the object).";
        return r;
    }
    if (auto c = loopCurve(L, tol)) r.trims.push_back(std::move(c));
    auto out = std::make_unique<ON_Brep>(b);
    for (int li : fill) out->DeleteLoop(out->m_L[li], true);
    for (int fi : walls) out->DeleteFace(out->m_F[fi], true);
    out->Compact();
    out->SetTrimTypeFlags(false)  /* recomputed: trims that lost their mate are boundary now */;
    if (!out->IsValid()) {
        r.why = "The hole could not be filled.";
        r.trims.clear();
        return r;
    }
    if (b.IsSolid() && !out->IsSolid()) {
        r.why = "The hole could not be filled: the object would not stay closed.";
        r.trims.clear();
        return r;
    }
    r.brep = std::move(out);
    r.filled = 1;
    return r;
}

// A face's outer boundary (and, without `keepHoles`, its holes) taken off; a face of a polysurface comes out.
UntrimResult untrimOuter(const ON_Brep& b, int face, bool keepHoles, double tol)
{
    UntrimResult r;
    const ON_BrepFace& f = b.m_F[face];
    if (const ON_BrepLoop* outer = f.OuterLoop(); outer && !outerIsNatural(f))
        if (auto c = loopCurve(*outer, tol)) r.trims.push_back(std::move(c));
    if (!keepHoles)
        for (const ON_BrepLoop* h : holesOf(f))
            if (auto c = loopCurve(*h, tol)) r.trims.push_back(std::move(c));
    auto rebuilt = faceOnSurface(f, keepHoles ? holesOf(f) : std::vector<const ON_BrepLoop*>{}, tol);
    if (!rebuilt) {
        r.why = "The face could not be rebuilt on its surface.";
        r.trims.clear();
        return r;
    }
    if (b.m_F.Count() == 1) {
        r.brep = std::move(rebuilt);
        return r;
    }
    auto rest = std::make_unique<ON_Brep>(b);
    rest->DeleteFace(rest->m_F[face], true);
    rest->Compact();
    rest->SetTrimTypeFlags(false)  /* recomputed: trims that lost their mate are boundary now */;
    if (!rest->IsValid()) {
        r.why = "The face could not be taken out of the polysurface.";
        r.trims.clear();
        return r;
    }
    r.brep = std::move(rest);
    r.separated.push_back(std::move(rebuilt));
    r.why = "The face came out of the polysurface on its own.";
    return r;
}

}  // namespace

bool isTrimmed(const ON_BrepFace& f) { return !holesOf(f).empty() || !outerIsNatural(f); }

UntrimResult untrimAtEdge(const ON_Brep& b, int edge, bool holesOnly, double tol)
{
    UntrimResult r;
    if (edge < 0 || edge >= b.m_E.Count()) {
        r.why = "Click an edge.";
        return r;
    }
    const ON_BrepEdge& e = b.m_E[edge];
    // A hole's edge (its loop is inner on one of the faces) first.
    for (int k = 0; k < e.TrimCount(); ++k)
        if (const ON_BrepTrim* t = e.Trim(k); t && t->Loop() && t->Loop()->m_type == ON_BrepLoop::inner)
            return fillHole(b, t->Loop()->m_loop_index, tol);
    if (holesOnly) {
        r.why = "That edge is not on a hole.";
        return r;
    }
    // An outer boundary: of the face (of those along this edge) that is trimmed there.
    for (int k = 0; k < e.TrimCount(); ++k) {
        const ON_BrepTrim* t = e.Trim(k);
        if (!t || onSurfaceSide(*t)) continue;
        const int fi = t->FaceIndexOf();
        if (fi >= 0 && !outerIsNatural(b.m_F[fi])) return untrimOuter(b, fi, true, tol);
    }
    r.why = "That edge is not a trim: the face already runs to its surface's edge there.";
    return r;
}

UntrimResult untrimAllHoles(const ON_Brep& b, double tol)
{
    UntrimResult r;
    auto cur = std::make_unique<ON_Brep>(b);
    for (int guard = 0; guard < 10000; ++guard) {
        int hole = -1;
        for (int li = 0; li < cur->m_L.Count() && hole < 0; ++li)
            if (cur->m_L[li].m_type == ON_BrepLoop::inner && cur->m_L[li].m_fi >= 0) hole = li;
        if (hole < 0) break;
        UntrimResult one = fillHole(*cur, hole, tol);
        if (!one.brep) {
            if (r.filled == 0) return one;
            r.why = one.why;
            break;
        }
        cur = std::move(one.brep);
        r.filled += one.filled;
        for (auto& c : one.trims) r.trims.push_back(std::move(c));
    }
    if (r.filled == 0) {
        r.why = "There are no holes.";
        return r;
    }
    r.brep = std::move(cur);
    return r;
}

UntrimResult untrimFace(const ON_Brep& b, int face, bool border, double tol)
{
    UntrimResult r;
    if (face < 0 || face >= b.m_F.Count()) {
        r.why = "Click a surface.";
        return r;
    }
    const ON_BrepFace& f = b.m_F[face];
    if (border ? outerIsNatural(f) : !isTrimmed(f)) {
        r.why = border ? "That surface's outer edge is not trimmed." : "That surface is not trimmed.";
        return r;
    }
    if (!border && outerIsNatural(f)) {
        // Only holes: fill them one by one (a polysurface keeps its walls closed up). Faces lining a hole go, so
        // the face is found again each time by a mark.
        auto cur = std::make_unique<ON_Brep>(b);
        for (int i = 0; i < cur->m_F.Count(); ++i) cur->m_F[i].m_face_user.i = 0;
        cur->m_F[face].m_face_user.i = 1;
        for (;;) {
            int at = -1;
            for (int i = 0; i < cur->m_F.Count() && at < 0; ++i)
                if (cur->m_F[i].m_face_user.i == 1) at = i;
            if (at < 0) break;
            const auto hs = holesOf(cur->m_F[at]);
            if (hs.empty()) break;
            UntrimResult one = fillHole(*cur, hs[0]->m_loop_index, tol);
            if (!one.brep) return one;
            cur = std::move(one.brep);
            ++r.filled;
            for (auto& c : one.trims) r.trims.push_back(std::move(c));
        }
        for (int i = 0; i < cur->m_F.Count(); ++i) cur->m_F[i].m_face_user.i = 0;
        r.brep = std::move(cur);
        return r;
    }
    return untrimOuter(b, face, border, tol);
}

}  // namespace dn
