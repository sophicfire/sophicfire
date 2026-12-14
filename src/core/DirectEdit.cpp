// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DirectEdit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

#include "core/AnnotationStyles.h"
#include "core/Boolean.h"
#include "core/EdgeRepair.h"
#include "core/FilletDrag.h"
#include "core/MoveEdge.h"
#include "core/Picking.h"

namespace dn {

namespace {

std::mutex& hookLock()
{
    static std::mutex m;
    return m;
}
FaceStretching& stretcher()
{
    static FaceStretching f;
    return f;
}
SolidBooleaning& booleaner()
{
    static SolidBooleaning f;
    return f;
}
PushBoolean& pushBooleanSetting()
{
    static PushBoolean b = PushBoolean::Auto;
    return b;
}

// Points along each edge of the face's loops (its boundary in 3D).
std::vector<ON_3dPoint> boundaryPoints(const ON_Brep& b, int face, int per = 16)
{
    std::vector<ON_3dPoint> out;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* lp = f.Loop(li);
        for (int t = 0; lp && t < lp->TrimCount(); ++t) {
            const ON_BrepTrim* tr = lp->Trim(t);
            const ON_BrepEdge* e = tr ? tr->Edge() : nullptr;
            if (!e) continue;
            const ON_Interval dom = e->Domain();
            for (int k = 0; k <= per; ++k) out.push_back(e->PointAt(dom.ParameterAt(double(k) / per)));
        }
    }
    return out;
}

// The range of the face along `n` (from its boundary).
ON_Interval extentAlong(const ON_Brep& b, int face, const ON_3dVector& n)
{
    double lo = 1e300, hi = -1e300;
    for (const ON_3dPoint& p : boundaryPoints(b, face)) {
        const double h = ON_3dVector(p) * n;
        lo = std::min(lo, h);
        hi = std::max(hi, h);
    }
    return ON_Interval(lo, hi);
}

// The outward normal of a face at a point of a trim's middle.
ON_3dVector normalAtTrim(const ON_Brep& b, const ON_BrepTrim& tr)
{
    const ON_BrepFace* f = tr.Face();
    if (!f) return ON_3dVector::ZeroVector;
    const ON_2dPoint uv = tr.PointAt(tr.Domain().Mid());
    ON_3dVector n = f->NormalAt(uv.x, uv.y);
    if (f->m_bRev) n = -n;
    n.Unitize();
    (void)b;
    return n;
}

// Faces next to `face` across an edge where the two meet smoothly (within about 2 degrees).
std::vector<int> tangentNeighbours(const ON_Brep& b, int face)
{
    std::vector<int> out;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* lp = f.Loop(li);
        for (int t = 0; lp && t < lp->TrimCount(); ++t) {
            const ON_BrepTrim* tr = lp->Trim(t);
            const ON_BrepEdge* e = tr ? tr->Edge() : nullptr;
            if (!e || e->TrimCount() != 2) continue;
            const ON_BrepTrim* other = e->Trim(0) == tr ? e->Trim(1) : e->Trim(0);
            if (!other || other->FaceIndexOf() == face) continue;
            // Both normals where the edge's middle is.
            const ON_3dVector a = normalAtTrim(b, *tr), c = normalAtTrim(b, *other);
            if (a * c > std::cos(2.0 * ON_PI / 180.0)) out.push_back(other->FaceIndexOf());
        }
    }
    return out;
}

// The faces next to each face (across any edge).
std::vector<std::set<int>> adjacency(const ON_Brep& b)
{
    std::vector<std::set<int>> adj(size_t(b.m_F.Count()));
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        std::vector<int> fs;
        for (int t = 0; t < e.TrimCount(); ++t)
            if (const ON_BrepTrim* tr = e.Trim(t)) fs.push_back(tr->FaceIndexOf());
        for (int a : fs)
            for (int c : fs)
                if (a != c && a >= 0 && c >= 0) adj[size_t(a)].insert(c);
    }
    return adj;
}

bool flatFace(const ON_Brep& b, int face, double tol, ON_Plane* plane = nullptr)
{
    const ON_BrepFace& f = b.m_F[face];
    ON_Plane pl;
    if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) return false;
    if (f.m_bRev) pl.Flip();
    if (plane) *plane = pl;
    return true;
}

// Each dragged face found again on the result: the face whose middle lies nearest where the old one's middle went,
// facing the way it now should.
std::vector<int> refind(const ON_Brep& before, const std::vector<int>& faces, const ON_Brep& after, const FaceDrag& d)
{
    std::vector<int> out;
    for (int fi : faces) {
        ON_3dPoint p = faceMiddle(before, fi);
        ON_3dVector n = outwardNormal(before, fi);
        if (d.kind == FaceDrag::Kind::Push) p = p + d.distance * n;
        else if (d.kind == FaceDrag::Kind::Move) p = p + d.move;
        else {
            p.Transform(d.rotation);
            n.Transform(d.rotation);
        }
        int best = -1;
        double bestDist = 1e300;
        for (int g = 0; g < after.m_F.Count(); ++g) {
            if (outwardNormal(after, g) * n < 0.95) continue;
            const double dist = faceMiddle(after, g).DistanceTo(p);
            if (dist < bestDist) bestDist = dist, best = g;
        }
        out.push_back(best);
    }
    return out;
}

// The faces in groups facing one way (flat faces whose normals agree); a curved face is a group of its own.
std::vector<std::vector<int>> groupsByNormal(const ON_Brep& b, const std::vector<int>& faces)
{
    std::vector<std::vector<int>> out;
    std::vector<ON_3dVector> dirs;
    for (int f : faces) {
        const ON_3dVector n = outwardNormal(b, f);
        size_t k = 0;
        while (k < dirs.size() && dirs[k] * n < 1 - 1e-9) ++k;
        if (k == dirs.size()) {
            dirs.push_back(n);
            out.emplace_back();
        }
        out[k].push_back(f);
    }
    return out;
}

double volumeOf(const ON_Brep& b)
{
    double v = 0;
    return objectVolume(b, v) ? std::abs(v) : 0.0;
}

}  // namespace

ON_3dPoint faceMiddle(const ON_Brep& b, int face)
{
    if (face < 0 || face >= b.m_F.Count()) return ON_3dPoint::UnsetPoint;
    const ON_BrepFace& f = b.m_F[face];
    ON_Plane pl;
    if (flatFace(b, face, 1e-6, &pl)) {
        // A flat face: the middle of its outer boundary's points, in its plane.
        ON_3dPoint sum(0, 0, 0);
        int n = 0;
        if (const ON_BrepLoop* lp = f.OuterLoop())
            for (int t = 0; t < lp->TrimCount(); ++t)
                if (const ON_BrepEdge* e = lp->Trim(t)->Edge())
                    for (int k = 0; k < 8; ++k) sum += e->PointAt(e->Domain().ParameterAt(k / 8.0)), ++n;
        if (n) return pl.ClosestPointTo(sum / n);
    }
    ON_2dPoint mid(0, 0);
    int n = 0;
    if (const ON_BrepLoop* lp = f.OuterLoop())
        for (int t = 0; t < lp->TrimCount(); ++t)
            if (const ON_BrepTrim* tr = lp->Trim(t))
                for (int k = 0; k < 8; ++k) mid += ON_2dVector(tr->PointAt(tr->Domain().ParameterAt(k / 8.0))), ++n;
    double u = f.Domain(0).Mid(), v = f.Domain(1).Mid();
    if (n) u = mid.x / n, v = mid.y / n;
    return f.PointAt(u, v);
}

ON_Plane facePartsFrame(const Document& doc)
{
    const auto parts = doc.faceParts();
    if (parts.empty()) return ON_Plane::UnsetPlane;
    ON_3dPoint sum(0, 0, 0);
    int n = 0;
    for (const auto& [id, fi] : parts)
        if (const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get())) sum += faceMiddle(*b, fi), ++n;
    const ON_Brep* first = ON_Brep::Cast(doc.find(parts[0].first)->geometry.get());
    const int f0 = parts[0].second;
    const ON_3dVector z = outwardNormal(*first, f0);
    ON_3dVector x = ON_3dVector::UnsetVector;
    ON_Plane pl;
    if (flatFace(*first, f0, 1e-6, &pl)) {
        // Along the face's longest straight-ish edge, laid in its plane.
        double longest = 0;
        if (const ON_BrepLoop* lp = first->m_F[f0].OuterLoop())
            for (int t = 0; t < lp->TrimCount(); ++t)
                if (const ON_BrepEdge* e = lp->Trim(t)->Edge()) {
                    ON_3dVector d = e->PointAtEnd() - e->PointAtStart();
                    d -= (d * z) * z;
                    if (d.Length() > longest) longest = d.Length(), x = d;
                }
    }
    if (!x.IsValid() || !x.Unitize()) {
        x.PerpendicularTo(z);
        x.Unitize();
    }
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    return ON_Plane(sum / std::max(n, 1), x, y);
}

void setFaceStretching(FaceStretching f)
{
    std::lock_guard<std::mutex> g(hookLock());
    stretcher() = std::move(f);
}

bool faceStretchingAvailable()
{
    std::lock_guard<std::mutex> g(hookLock());
    return bool(stretcher());
}

void setSolidBooleaning(SolidBooleaning f)
{
    std::lock_guard<std::mutex> g(hookLock());
    booleaner() = std::move(f);
}

namespace {
SolidsFusing& fuser()
{
    static SolidsFusing f;
    return f;
}
}  // namespace

void setSolidsFusing(SolidsFusing f)
{
    std::lock_guard<std::mutex> g(hookLock());
    fuser() = std::move(f);
}

namespace {
SolidsCutting& multiCutter()
{
    static SolidsCutting f;
    return f;
}
}  // namespace

void setSolidsCutting(SolidsCutting f)
{
    std::lock_guard<std::mutex> g(hookLock());
    multiCutter() = std::move(f);
}

bool solidsCuttingInstalled()
{
    std::lock_guard<std::mutex> g(hookLock());
    return bool(multiCutter());
}

std::vector<std::unique_ptr<ON_Brep>> cutSolidsAtOnce(const ON_Brep& body, const std::vector<const ON_Brep*>& tools, DirectBooleanOp op,
                                                      double tol, std::string& why)
{
    SolidsCutting f;
    {
        std::lock_guard<std::mutex> g(hookLock());
        f = multiCutter();
    }
    if (!f) {
        why = "no multi-tool Boolean installed";
        return {};
    }
    return f(body, tools, op, tol, why);
}

bool solidsFusingInstalled()
{
    std::lock_guard<std::mutex> g(hookLock());
    return bool(fuser());
}

std::vector<std::unique_ptr<ON_Brep>> fuseSolids(const std::vector<const ON_Brep*>& solids, double tol, std::string& why)
{
    SolidsFusing f;
    {
        std::lock_guard<std::mutex> g(hookLock());
        f = fuser();
    }
    if (!f) {
        why = "no fusing installed";
        return {};
    }
    return f(solids, tol, why);
}

bool solidBooleaningInstalled()
{
    std::lock_guard<std::mutex> g(hookLock());
    return bool(booleaner());
}

std::vector<std::unique_ptr<ON_Brep>> directBoolean(const ON_Brep& a, const ON_Brep& b, DirectBooleanOp op, double tol,
                                                    std::string& why)
{
    SolidBooleaning f;
    {
        std::lock_guard<std::mutex> g(hookLock());
        f = booleaner();
    }
    if (f) return f(a, b, op, tol, why);
    const BooleanOp o = op == DirectBooleanOp::Union ? BooleanOp::Union
                        : op == DirectBooleanOp::Difference ? BooleanOp::Difference
                                                            : BooleanOp::Intersection;
    BooleanResult r = booleanSolids(a, b, o, tol);
    why = r.error;
    return std::move(r.breps);
}

PushBoolean pushBoolean()
{
    std::lock_guard<std::mutex> g(hookLock());
    return pushBooleanSetting();
}

void setPushBoolean(PushBoolean b)
{
    std::lock_guard<std::mutex> g(hookLock());
    pushBooleanSetting() = b;
}

std::optional<ON_Plane> stretchCut(const ON_Brep& b, const std::vector<int>& faces, double tol, std::string& why, double* depth)
{
    if (faces.empty()) {
        why = "No faces.";
        return std::nullopt;
    }
    ON_Plane first;
    if (!flatFace(b, faces[0], tol, &first)) {
        why = "Only flat faces are stretched.";
        return std::nullopt;
    }
    const ON_3dVector n = first.zaxis;
    for (int f : faces) {
        ON_Plane pl;
        if (!flatFace(b, f, tol, &pl) || pl.zaxis * n < 1 - 1e-9) {
            why = "The faces do not all face the same way.";
            return std::nullopt;
        }
    }
    const int nf = b.m_F.Count();
    std::vector<ON_Interval> ext(static_cast<size_t>(nf));
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < nf; ++i) {
        ext[size_t(i)] = extentAlong(b, i, n);
        lo = std::min(lo, ext[size_t(i)].Min());
        hi = std::max(hi, ext[size_t(i)].Max());
    }
    const double span = hi - lo;
    // The faces and those meeting them smoothly (a fillet round the top): the cut goes just below the lowest of them.
    std::set<int> group(faces.begin(), faces.end());
    for (int f : faces)
        for (int g : tangentNeighbours(b, f)) group.insert(g);
    double gmin = 1e300;
    for (int g : group) gmin = std::min(gmin, ext[size_t(g)].Min());
    const double h = gmin - 0.01 * span;
    if (!(h > lo + 0.005 * span)) {
        why = "There is no straight part below the faces to stretch.";
        return std::nullopt;
    }
    const double eps = std::max(tol, 1e-9 * span);
    // What the cut crosses must be straight walls along the normal; what lies above must be joined to the faces.
    for (int i = 0; i < nf; ++i) {
        const ON_Interval& e = ext[size_t(i)];
        if (e.Min() < h - eps && e.Max() > h + eps) {
            const ON_BrepFace& f = b.m_F[i];
            bool wall = true;
            for (int k = 0; k < 3 && wall; ++k)
                for (int m = 0; m < 3 && wall; ++m) {
                    const double u = f.Domain(0).ParameterAt(0.2 + 0.3 * k), v = f.Domain(1).ParameterAt(0.2 + 0.3 * m);
                    ON_3dVector nn = f.NormalAt(u, v);
                    wall = std::abs(nn * n) < 1e-6;
                }
            if (!wall) {
                why = "The solid's sides are not straight below the faces.";
                return std::nullopt;
            }
        }
    }
    const auto adj = adjacency(b);
    std::set<int> reached(faces.begin(), faces.end());
    std::vector<int> stack(faces.begin(), faces.end());
    while (!stack.empty()) {
        const int f = stack.back();
        stack.pop_back();
        for (int g : adj[size_t(f)])
            if (!reached.count(g) && ext[size_t(g)].Min() >= h - eps) reached.insert(g), stack.push_back(g);
    }
    for (int i = 0; i < nf; ++i)
        if (ext[size_t(i)].Min() >= h - eps && !reached.count(i)) {
            why = "Something else lies above the faces' level.";
            return std::nullopt;
        }
    // Card 39K-bug: a stretch moves everything above the cut. What stands on the faces (a shaft on its shoulder, inside
    // the faces' outline seen along the normal) rides with them, as asked; what rises beside them (an L's upright next
    // to the base's top) would grow too: then no stretch, the faces are moved on their own.
    double gmax = -1e300;
    for (int g : group) gmax = std::max(gmax, ext[size_t(g)].Max());
    {
        ON_Plane pl(ON_3dPoint::Origin, n);
        std::vector<std::vector<ON_2dPoint>> outlines;  // each picked face's outer loop, seen along the normal
        for (int f : faces) {
            const ON_BrepLoop* lp = b.m_F[f].OuterLoop();
            std::vector<ON_2dPoint> poly;
            for (int t = 0; lp && t < lp->TrimCount(); ++t) {
                const ON_BrepTrim* tr = lp->Trim(t);
                const ON_BrepEdge* e = tr ? tr->Edge() : nullptr;
                if (!e) continue;
                const ON_Interval dom = e->Domain();
                for (int k = 0; k < 16; ++k) {
                    const double u = tr->m_bRev3d ? 1 - k / 16.0 : k / 16.0;
                    double s = 0, r = 0;
                    pl.ClosestPointTo(e->PointAt(dom.ParameterAt(u)), &s, &r);
                    poly.emplace_back(s, r);
                }
            }
            if (poly.size() >= 3) outlines.push_back(std::move(poly));
        }
        auto over = [&](const ON_3dPoint& p) {  // inside (or on) one of the outlines
            double s = 0, r = 0;
            pl.ClosestPointTo(p, &s, &r);
            for (const auto& poly : outlines) {
                bool in = false;
                double near = 1e300;
                for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                    const ON_2dPoint &a = poly[i], &c = poly[j];
                    if ((a.y > r) != (c.y > r) && s < (c.x - a.x) * (r - a.y) / (c.y - a.y) + a.x) in = !in;
                    const ON_2dVector ac = c - a, ap = ON_2dPoint(s, r) - a;
                    const double len2 = ac.x * ac.x + ac.y * ac.y;
                    const double tt = len2 > 0 ? std::clamp((ap.x * ac.x + ap.y * ac.y) / len2, 0.0, 1.0) : 0;
                    near = std::min(near, ON_2dPoint(s, r).DistanceTo(a + tt * ac));
                }
                if (in || near <= 10 * eps) return true;
            }
            return false;
        };
        for (int i = 0; i < nf; ++i) {
            if (!(ext[size_t(i)].Max() > gmax + eps)) continue;
            for (const ON_3dPoint& p : boundaryPoints(b, i))
                if (ON_3dVector(p) * n > gmax + eps && !over(p)) {
                    why = "Other parts of the solid rise above the faces beside them: a stretch would move them too.";
                    return std::nullopt;
                }
        }
    }
    if (depth) {
        // Down to the highest point of what lies wholly below the cut and is not a straight wall.
        double floor = lo;
        for (int i = 0; i < nf; ++i) {
            const ON_Interval& e = ext[size_t(i)];
            if (e.Max() > h - eps) continue;
            const ON_BrepFace& f = b.m_F[i];
            const ON_3dVector nn = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
            ON_Plane pl;
            const bool wall = std::abs(nn * n) < 1e-6 &&
                              (!f.SurfaceOf()->IsPlanar(&pl, tol) || std::abs(pl.zaxis * n) < 1e-6);
            if (!wall) floor = std::max(floor, e.Max());
        }
        *depth = h - floor;
    }
    ON_Plane cut(ON_3dPoint::Origin + h * n, n);
    cut.SetOrigin(cut.ClosestPointTo(faceMiddle(b, faces[0])));
    return cut;
}

FaceDragResult dragFaces(const ON_Brep& b, const std::vector<int>& faces, const FaceDrag& d, double tol)
{
    FaceDragResult r;
    if (!b.IsSolid()) {
        r.why = "Faces are pushed and pulled on closed solids.";
        return r;
    }
    std::vector<int> fs;
    for (int f : faces)
        if (f >= 0 && f < b.m_F.Count() && std::find(fs.begin(), fs.end(), f) == fs.end()) fs.push_back(f);
    if (fs.empty()) {
        r.why = "No faces.";
        return r;
    }
    auto done = [&](MoveFacesResult m, const char* how) {
        r.brep = std::move(m.brep);
        r.why = m.why;
        if (r.brep) {
            r.how = how;
            r.faces = refind(b, fs, *r.brep, d);
        }
        return std::move(r);
    };
    std::string planarWhy;
    const bool planar = planarSolid(b, tol, &planarWhy);
    switch (d.kind) {
    case FaceDrag::Kind::Push: {
        if (std::abs(d.distance) <= tol) {
            r.why = "The move is too small.";
            return r;
        }
        if (planar) {
            std::vector<std::pair<int, ON_Plane>> planes;
            for (int f : fs) {
                ON_Plane pl;
                flatFace(b, f, tol, &pl);
                pl.SetOrigin(pl.origin + d.distance * pl.zaxis);
                planes.emplace_back(f, pl);
            }
            return done(movePlanes(b, planes, tol), "planar");
        }
        std::string why;
        FaceStretching stretch;
        {
            std::lock_guard<std::mutex> g(hookLock());
            stretch = stretcher();
        }
        // Faces facing different ways (two sides of a filleted box): stretched one way after the other.
        if (stretch) {
            const auto groups = groupsByNormal(b, fs);
            bool all = true;
            for (const auto& g : groups) all = all && stretchCut(b, g, tol, why).has_value();
            if (all) {
                std::unique_ptr<ON_Brep> work = std::make_unique<ON_Brep>(b);
                std::vector<std::vector<int>> left = groups;
                for (size_t gi = 0; gi < left.size(); ++gi) {
                    double depth = 0;
                    auto cut = stretchCut(*work, left[gi], tol, why, &depth);
                    if (!cut) {
                        r.why = why;
                        return r;
                    }
                    if (d.distance < 0 && -d.distance >= depth - tol) {
                        r.why = "Pushed in that far, the face would pass where the solid's sides stop being straight.";
                        return r;
                    }
                    // Where the solid can be stretched, its answer stands: offsetting the face instead would cut into
                    // the fillets round it.
                    MoveFacesResult m = stretch(*work, *cut, d.distance, tol);
                    if (!m.brep) {
                        r.why = m.why;
                        return r;
                    }
                    for (size_t gk = gi + 1; gk < left.size(); ++gk) {
                        left[gk] = refind(*work, left[gk], *m.brep, FaceDrag{FaceDrag::Kind::Move, 0, ON_3dVector::ZeroVector, {}});
                        if (std::find(left[gk].begin(), left[gk].end(), -1) != left[gk].end()) {
                            r.why = "The faces could not be found again after stretching.";
                            return r;
                        }
                    }
                    work = std::move(m.brep);
                }
                // Batch 33C: the sides' edges cut where the solid was split, run on in one straight line: made one again
                // (a stretched box said 33 edges and 26 vertices for 9 faces). The faces are not changed.
                if (ON_Brep merged(*work); mergeAllEdges(merged, ON_PI / 360).first > 0 && merged.IsValid() && merged.IsSolid())
                    *work = std::move(merged);
                r.brep = std::move(work);
                r.how = "stretch";
                r.faces = refind(b, fs, *r.brep, d);
                return r;
            }
        }
        if (!faceOffsettingAvailable()) {
            r.why = "Pushing faces of a solid with curved faces needs Sophicfire built with OCCT.";
            return r;
        }
        // Each face along its own normal (moveFaces' curved way takes the part of one move along each normal: one
        // face at a time keeps each at the whole distance).
        if (fs.size() == 1) return done(moveFaces(b, fs, d.distance * outwardNormal(b, fs[0]), true, tol), "offset");
        std::unique_ptr<ON_Brep> work = std::make_unique<ON_Brep>(b);
        // Faces moved one by one change the brep: they are found again each time.
        std::vector<int> left = fs;
        for (size_t i = 0; i < left.size(); ++i) {
            MoveFacesResult m = moveFaces(*work, {left[i]}, d.distance * outwardNormal(*work, left[i]), true, tol);
            if (!m.brep) {
                r.why = m.why;
                return r;
            }
            std::vector<int> rest(left.begin() + long(i) + 1, left.end());
            const std::vector<int> found = refind(*work, rest, *m.brep, FaceDrag{FaceDrag::Kind::Move, 0, ON_3dVector::ZeroVector, {}});
            for (size_t k = 0; k < rest.size(); ++k) left[i + 1 + k] = found[k];
            if (std::find(found.begin(), found.end(), -1) != found.end()) {
                r.why = "The faces could not be found again after moving the first.";
                return r;
            }
            work = std::move(m.brep);
        }
        r.brep = std::move(work);
        r.how = "offset";
        r.faces = refind(b, fs, *r.brep, d);
        return r;
    }
    case FaceDrag::Kind::Move: {
        if (d.move.Length() <= tol) {
            r.why = "The move is too small.";
            return r;
        }
        if (planar) return done(moveFaces(b, fs, d.move, false, tol), "planar");
        // Straight along the faces' normal (all facing one way): a push.
        const ON_3dVector n = outwardNormal(b, fs[0]);
        bool along = ON_CrossProduct(d.move, n).Length() <= 1e-6 * d.move.Length();
        for (int f : fs) along = along && outwardNormal(b, f) * n > 1 - 1e-9;
        if (along) {
            FaceDrag p;
            p.distance = d.move * n;
            FaceDragResult pr = dragFaces(b, fs, p, tol);
            pr.faces = pr.brep ? refind(b, fs, *pr.brep, d) : std::vector<int>{};
            return pr;
        }
        r.why = "Faces of solids with curved faces move along their normal only (" + planarWhy + ")";
        return r;
    }
    case FaceDrag::Kind::Rotate: {
        if (d.rotation.IsIdentity(1e-12)) {
            r.why = "The turn is too small.";
            return r;
        }
        if (!planar) {
            r.why = "Faces turn on solids bounded by planes only (" + planarWhy + ")";
            return r;
        }
        std::vector<std::pair<int, ON_Plane>> planes;
        for (int f : fs) {
            ON_Plane pl;
            flatFace(b, f, tol, &pl);
            pl.Transform(d.rotation);
            planes.emplace_back(f, pl);
        }
        return done(movePlanes(b, planes, tol), "planar");
    }
    }
    return r;
}

namespace {

// Each object's picked faces.
std::map<ObjectId, std::vector<int>> facesByObject(const Document& doc)
{
    std::map<ObjectId, std::vector<int>> out;
    for (const auto& [id, f] : doc.faceParts()) out[id].push_back(f);
    return out;
}

struct Worked {
    std::map<ObjectId, std::shared_ptr<FaceDragResult>> results;
    std::string why, how;
};

bool sameDrag(const FaceDrag& a, const FaceDrag& b)
{
    if (a.kind != b.kind) return false;
    if (a.kind == FaceDrag::Kind::Push) return a.distance == b.distance;
    if (a.kind == FaceDrag::Kind::Move) return a.move == b.move;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (a.rotation.m_xform[i][j] != b.rotation.m_xform[i][j]) return false;
    return true;
}

// The drag worked out for every object, the last one kept (a preview asked again, then the release, cost nothing).
Worked work(const Document& doc, const FaceDrag& d)
{
    static std::mutex m;
    static struct {
        std::vector<std::pair<ObjectId, int>> parts;
        std::vector<const ON_Geometry*> geoms;
        FaceDrag drag;
        Worked worked;
        bool set = false;
    } cache;
    const auto parts = doc.faceParts();
    std::vector<const ON_Geometry*> geoms;
    for (const auto& p : parts) geoms.push_back(doc.find(p.first)->geometry.get());
    {
        std::lock_guard<std::mutex> g(m);
        if (cache.set && cache.parts == parts && cache.geoms == geoms && sameDrag(cache.drag, d)) return cache.worked;
    }
    Worked w;
    for (const auto& [id, fs] : facesByObject(doc)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        auto r = std::make_shared<FaceDragResult>(dragFaces(*b, fs, d, doc.absoluteTolerance()));
        if (!r->brep) {
            w.results.clear();
            w.why = r->why;
            break;
        }
        if (w.how.find(r->how) == std::string::npos) w.how += (w.how.empty() ? "" : "+") + r->how;
        w.results[id] = r;
    }
    std::lock_guard<std::mutex> g(m);
    cache.parts = parts;
    cache.geoms = geoms;
    cache.drag = d;
    cache.worked = w;
    cache.set = true;
    return w;
}

std::string howText(const std::string& how)
{
    std::string out;
    size_t start = 0;
    while (start <= how.size()) {
        const size_t end = std::min(how.find('+', start), how.size());
        const std::string h = how.substr(start, end - start);
        const char* t = h == "planar" ? "planar (Sophicfire)" : h == "stretch" ? "stretch (OCCT)" : h == "offset" ? "offset (OCCT)" : "";
        if (*t) out += (out.empty() ? "" : ", ") + std::string(t);
        start = end + 1;
    }
    return out;
}

}  // namespace

PreviewPolyline stretchedLine(const PreviewPolyline& line, const ON_Plane& cut, double d)
{
    // Heights along the normal: above the cut moved by d; pushed in, the slab between d and 0 closed up (to d).
    auto height = [&](const ON_3dPoint& p) { return (p - cut.origin) * cut.zaxis; };
    auto mapped = [&](const ON_3dPoint& p) {
        const double s = height(p);
        if (s > 0) return p + d * cut.zaxis;
        if (d < 0 && s > d) return p + (d - s) * cut.zaxis;
        return p;
    };
    PreviewPolyline out;
    for (size_t i = 0; i < line.size(); ++i) {
        if (i > 0) {
            // Where the segment crosses a level the map bends at, a point there.
            const double a = height(line[i - 1]), c = height(line[i]);
            for (double level : {0.0, std::min(d, 0.0)})
                if ((a - level) * (c - level) < 0) {
                    const double t = (level - a) / (c - a);
                    out.push_back(mapped(line[i - 1] + t * (line[i] - line[i - 1])));
                }
        }
        out.push_back(mapped(line[i]));
    }
    return out;
}

namespace {

// The face's loops moved `d` along the face's own normal where each point is (an offset face's outline, for the drag's
// preview of OCCT's offsetting, worked out only on release).
std::vector<PreviewPolyline> offsetOutline(const ON_Brep& b, int face, double d)
{
    std::vector<PreviewPolyline> out;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* lp = f.Loop(li);
        PreviewPolyline line;
        for (int t = 0; lp && t < lp->TrimCount(); ++t) {
            const ON_BrepTrim* tr = lp->Trim(t);
            if (!tr) continue;
            for (int k = 0; k < 24; ++k) {
                const ON_2dPoint uv = tr->PointAt(tr->Domain().ParameterAt(k / 24.0));
                ON_3dVector n = f.NormalAt(uv.x, uv.y);
                if (f.m_bRev) n = -n;
                n.Unitize();
                line.push_back(f.PointAt(uv.x, uv.y) + d * n);
            }
        }
        if (!line.empty()) {
            line.push_back(line.front());
            out.push_back(std::move(line));
        }
    }
    return out;
}

}  // namespace

Preview faceDragPreview(const Document& doc, const FaceDrag& d)
{
    // Each object as quickly as it can be shown: a solid bounded by planes worked out whole (a few milliseconds); a push
    // OCCT would stretch drawn by stretching the solid's lines; a push OCCT would offset drawn as the faces' outlines
    // moved. The OCCT results are made on release (each takes a tenth of a second or more).
    Preview pv;
    pv.highlight = true;
    const double tol = doc.absoluteTolerance();
    std::vector<std::string> hows;
    std::string why;
    for (const auto& [id, fs] : facesByObject(doc)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        if (!b) continue;
        FaceDrag one = d;
        const bool planar = planarSolid(*b, tol);
        if (!planar && d.kind == FaceDrag::Kind::Move) {
            // Straight along the faces' normal: a push.
            const ON_3dVector n = outwardNormal(*b, fs[0]);
            bool along = d.move.Length() > tol && ON_CrossProduct(d.move, n).Length() <= 1e-6 * d.move.Length();
            for (int f : fs) along = along && outwardNormal(*b, f) * n > 1 - 1e-9;
            if (along) one = FaceDrag{FaceDrag::Kind::Push, d.move * n, ON_3dVector::ZeroVector, {}};
        }
        if (!planar && one.kind == FaceDrag::Kind::Push && b->IsSolid() && std::abs(one.distance) > tol) {
            std::string w;
            if (faceStretchingAvailable()) {
                const auto groups = groupsByNormal(*b, fs);
                std::vector<ON_Plane> cuts;
                bool tooFar = false;
                for (const auto& g : groups) {
                    double depth = 0;
                    auto cut = stretchCut(*b, g, tol, w, &depth);
                    if (!cut) break;
                    tooFar = tooFar || (one.distance < 0 && -one.distance >= depth - tol);
                    cuts.push_back(*cut);
                }
                if (cuts.size() == groups.size()) {
                    if (tooFar) {
                        why = "Pushed in that far, the face would pass where the solid's sides stop being straight.";
                        break;
                    }
                    pv.quiet.push_back(id);
                    for (auto line : wireframe(*b)) {
                        for (const ON_Plane& cut : cuts) line = stretchedLine(line, cut, one.distance);
                        pv.shapes.push_back(std::move(line));
                    }
                    hows.push_back("stretch");
                    continue;
                }
            }
            if (faceOffsettingAvailable()) {
                for (int f : fs)
                    for (auto& line : offsetOutline(*b, f, one.distance)) pv.shapes.push_back(std::move(line));
                hows.push_back("offset");
                continue;
            }
        }
        // Worked out whole (fast here: planar, or refused at once).
        FaceDragResult r = dragFaces(*b, fs, d, tol);
        if (!r.brep) {
            why = r.why;
            break;
        }
        pv.quiet.push_back(id);
        for (auto& piece : wireframe(*r.brep)) pv.shapes.push_back(std::move(piece));
        hows.push_back(r.how);
    }
    if (!why.empty()) {
        Preview bad;
        bad.readout = why;
        // The faces as they are, red: this drag cannot be made.
        PreviewMarks m;
        m.color = ON_Color(220, 40, 40);
        for (const auto& [id, f] : doc.faceParts())
            if (const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get())) {
                PreviewMarks one = faceHoverMarks(*b, f);
                for (auto& c : one.curves) m.curves.push_back(c);
            }
        bad.marks.push_back(std::move(m));
        return bad;
    }
    std::string how;
    for (const auto& h : hows)
        if (how.find(h) == std::string::npos) how += (how.empty() ? "" : "+") + h;
    pv.readout = howText(how);
    return pv;
}

FaceDragApplied applyFaceDrag(Document& doc, const FaceDrag& d)
{
    FaceDragApplied a;
    const Worked w = work(doc, d);
    if (w.results.empty()) {
        a.why = w.why.empty() ? "Nothing to drag." : w.why;
        return a;
    }
    a.how = howText(w.how);
    const double tol = doc.absoluteTolerance();
    doc.beginUndo("Drag faces");
    std::vector<std::pair<ObjectId, int>> picked;
    for (const auto& [id, r] : w.results) {
        const ON_Brep* before = ON_Brep::Cast(doc.find(id)->geometry.get());
        std::unique_ptr<ON_Brep> result = std::make_unique<ON_Brep>(*r->brep);
        std::vector<int> faces = r->faces;
        bool merged = false;
        if (pushBoolean() == PushBoolean::Auto && d.kind == FaceDrag::Kind::Push && before) {
            const double vtol = std::max(1e-9, 1e-6 * std::max(volumeOf(*before), volumeOf(*result)));
            ON_BoundingBox box = result->BoundingBox();
            box.Union(before->BoundingBox());  // pushed in: the slab swept lies in the solid as it was
            std::vector<ObjectId> others;
            for (const Object& o : doc.objects())
                if (o.id != id && doc.isSelectable(o) && !w.results.count(o.id))
                    if (const ON_Brep* ob = ON_Brep::Cast(o.geometry.get()); ob && ob->IsSolid()) {
                        ON_BoundingBox obox = ob->BoundingBox();
                        ON_BoundingBox meet;
                        if (meet.Intersection(box, obox)) others.push_back(o.id);
                    }
            // The slab swept (pushed in): the part of the solid taken away.
            std::unique_ptr<ON_Brep> slab;
            if (d.distance < 0 && !others.empty()) {
                std::string why;
                auto s = directBoolean(*before, *result, DirectBooleanOp::Difference, tol, why);
                if (s.size() == 1) slab = std::move(s[0]);
            }
            for (ObjectId oid : others) {
                const ON_Brep* ob = ON_Brep::Cast(doc.find(oid)->geometry.get());
                std::string why;
                if (d.distance > 0) {
                    // Out: joined when the push reaches into it further than the solid did before.
                    double now = 0, then = 0;
                    for (auto& p : directBoolean(*result, *ob, DirectBooleanOp::Intersection, tol, why)) now += volumeOf(*p);
                    if (now <= vtol) continue;
                    for (auto& p : directBoolean(*before, *ob, DirectBooleanOp::Intersection, tol, why)) then += volumeOf(*p);
                    if (now <= then + vtol) continue;
                    auto u = directBoolean(*result, *ob, DirectBooleanOp::Union, tol, why);
                    if (u.size() != 1) continue;
                    result = std::move(u[0]);
                    doc.remove(oid);
                    merged = true;
                    ++a.joined;
                } else if (slab) {
                    // In: the swept slab carved out of the solid it reaches.
                    double now = 0;
                    for (auto& p : directBoolean(*slab, *ob, DirectBooleanOp::Intersection, tol, why)) now += volumeOf(*p);
                    if (now <= vtol) continue;
                    auto c = directBoolean(*ob, *slab, DirectBooleanOp::Difference, tol, why);
                    if (c.empty()) continue;
                    doc.replace(oid, *c[0]);
                    for (size_t k = 1; k < c.size(); ++k) doc.add(*c[k], doc.find(oid)->layer);
                    ++a.carved;
                }
            }
        }
        {
            // Card 60A (core/PartNames.h): the dragged faces' names follow them.
            PartHint hint;
            for (const auto& [pid, f] : doc.faceParts()) {
                if (pid != id) continue;
                if (d.kind == FaceDrag::Kind::Push) hint.offset[f] = d.distance;
                else if (d.kind == FaceDrag::Kind::Move) hint.moved[f] = ON_Xform::TranslationTransformation(d.move);
                else hint.moved[f] = d.rotation;
            }
            doc.notePartHint(id, hint);
        }
        doc.replace(id, *result);
        ++a.changed;
        if (!merged)
            for (int f : faces)
                if (f >= 0) picked.emplace_back(id, f);
    }
    doc.endUndo();
    doc.setFaceParts(picked);
    return a;
}

PreviewMarks faceHoverMarks(const ON_Brep& b, int face)
{
    PreviewMarks m;
    m.color = ON_Color(90, 160, 255);
    m.width = 2.6f;
    if (face < 0 || face >= b.m_F.Count()) return m;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* lp = f.Loop(li);
        for (int t = 0; lp && t < lp->TrimCount(); ++t)
            if (const ON_BrepEdge* e = lp->Trim(t)->Edge())
                if (ON_Curve* c = e->DuplicateCurve()) m.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    }
    return m;
}

PreviewMarks edgeHoverMarks(const ON_Brep& b, int edge)
{
    PreviewMarks m;
    m.color = ON_Color(90, 160, 255);
    m.width = 4.0f;
    if (edge >= 0 && edge < b.m_E.Count())
        if (ON_Curve* c = b.m_E[edge].DuplicateCurve()) m.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    return m;
}

std::vector<PreviewMarks> facePartMarks(const Document& doc)
{
    std::vector<PreviewMarks> out;
    const auto parts = doc.faceParts();
    if (parts.empty()) return out;
    PreviewMarks m;
    m.color = ON_Color(31, 111, 235);
    for (const auto& [id, fi] : parts)
        if (const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get()))
            for (auto& c : faceHoverMarks(*b, fi).curves) m.curves.push_back(c);
    out.push_back(std::move(m));
    return out;
}

// ---- picked edges moved with the gumball (2026-12-03)

namespace {

std::map<ObjectId, std::vector<int>> edgesByObject(const Document& doc)
{
    std::map<ObjectId, std::vector<int>> out;
    for (const auto& [id, ei] : doc.edgeParts()) {
        const Object* o = doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (b && ei >= 0 && ei < b->m_E.Count()) out[id].push_back(ei);
    }
    return out;
}

ON_3dPoint edgeMiddle(const ON_BrepEdge& e) { return e.PointAt(e.Domain().ParameterAt(0.5)); }

}  // namespace

ON_Plane edgePartsFrame(const Document& doc)
{
    const auto parts = doc.edgeParts();
    if (parts.empty()) return ON_Plane::UnsetPlane;
    const auto& [id, ei] = parts.back();
    const Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || ei < 0 || ei >= b->m_E.Count()) return ON_Plane::UnsetPlane;
    const ON_BrepEdge& e = b->m_E[ei];
    ON_3dVector x = e.PointAtEnd() - e.PointAtStart();
    if (!x.Unitize()) return ON_Plane::UnsetPlane;
    // Out of the solid between the two faces: FilletEdge's arrow points in on an outer edge, out on an inner one.
    const EdgeHandle h = edgeHandle(*b, ei);
    ON_3dVector z = h.valid() ? (h.convex ? -h.dir : h.dir) : ON_3dVector::ZAxis;
    z -= (z * x) * x;
    if (!z.Unitize()) z.PerpendicularTo(x), z.Unitize();
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    return ON_Plane(edgeMiddle(e), x, y);
}

EdgeDragApplied applyEdgeDrag(Document& doc, const ON_3dVector& move)
{
    EdgeDragApplied out;
    const double tol = doc.absoluteTolerance();
    if (move.Length() <= tol) {
        out.why = "The move is too short.";
        return out;
    }
    std::vector<std::pair<ObjectId, std::unique_ptr<ON_Brep>>> made;
    std::vector<std::pair<ObjectId, ON_3dPoint>> wanted;  // where each moved edge's middle should be
    for (const auto& [id, edges] : edgesByObject(doc)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        MoveEdgesResult r = moveEdges(*b, edges, move, tol);
        if (!r.brep) {
            out.why = r.why.empty() ? "The edges cannot be moved that way." : r.why;
            return out;
        }
        for (int ei : edges) wanted.push_back({id, edgeMiddle(b->m_E[ei]) + move});
        made.emplace_back(id, std::move(r.brep));
    }
    if (made.empty()) {
        out.why = "No edges of a solid are picked.";
        return out;
    }
    doc.beginUndo("Move edges");
    for (const auto& [id, b] : made)
        if (doc.replace(id, *b)) ++out.changed;
    doc.endUndo();
    // The moved edges picked again where found.
    std::vector<std::pair<ObjectId, int>> again;
    for (const auto& [id, p] : wanted) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        for (int e = 0; b && e < b->m_E.Count(); ++e)
            if (edgeMiddle(b->m_E[e]).DistanceTo(p) <= 10 * tol) {
                again.push_back({id, e});
                break;
            }
    }
    doc.setEdgeParts(again);
    return out;
}

Preview edgeDragPreview(const Document& doc, const ON_3dVector& move)
{
    Preview pv;
    pv.highlight = true;
    const double tol = doc.absoluteTolerance();
    if (move.Length() <= tol) return pv;
    for (const auto& [id, edges] : edgesByObject(doc)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        MoveEdgesResult r = moveEdges(*b, edges, move, tol);
        if (!r.brep) {
            pv.shapes.clear();
            pv.readout = r.why;
            return pv;
        }
        for (auto& line : wireframe(*r.brep)) pv.shapes.push_back(std::move(line));
        pv.quiet.push_back(id);
    }
    return pv;
}

}  // namespace dn
