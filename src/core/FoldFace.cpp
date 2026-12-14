// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FoldFace.h"

#include <cmath>
#include <vector>

#include "core/FaceEdit.h"
#include "core/MoveEdge.h"

namespace dn {

namespace {

struct Frame {
    ON_Plane plane;     // the face's plane
    ON_3dVector n;      // the face's outward normal
    ON_3dVector d;      // along the fold line
    ON_3dVector across;  // in the face, square to the line, towards `side`
};

bool frameOf(const ON_Brep& b, int face, const ON_3dPoint& a, const ON_3dPoint& z, const ON_3dPoint& side, Frame& f)
{
    if (face < 0 || face >= b.m_F.Count()) return false;
    ON_Plane pl;
    if (!b.m_F[face].SurfaceOf() || !b.m_F[face].SurfaceOf()->IsPlanar(&pl, 1e-6)) return false;
    if (b.m_F[face].m_bRev) pl.Flip();
    f.plane = pl;
    f.n = pl.zaxis;
    f.d = z - a;
    f.d -= (f.d * f.n) * f.n;
    if (!f.d.Unitize()) return false;
    f.across = ON_CrossProduct(f.n, f.d);
    if ((side - a) * f.across < 0) f.across = -f.across;
    return true;
}

// p turned by `angle` (radians) about the line through a along d, the way that lifts points across the line along n.
ON_3dPoint turned(const ON_3dPoint& p, const ON_3dPoint& a, const Frame& f, const ON_3dVector& across, double angle)
{
    ON_Xform r;
    r.Rotation(angle, f.d, a);
    ON_3dPoint q = r * p;
    // Which way round lifts: try a point straight across the line.
    const ON_3dPoint probe = a + across;
    if (((r * probe) - probe) * f.n * angle < 0) {
        r.Rotation(-angle, f.d, a);
        q = r * p;
    }
    return q;
}

// p pressed onto the face's plane (a snap seen edge-on, in a view along the face, can land on an edge behind it).
ON_3dPoint onPlane(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    ON_Plane pl;
    if (face < 0 || face >= b.m_F.Count() || !b.m_F[face].SurfaceOf() || !b.m_F[face].SurfaceOf()->IsPlanar(&pl, 1e-6)) return p;
    return pl.ClosestPointTo(p);
}

}  // namespace

double foldAngleAt(const ON_Brep& b, int face, const ON_3dPoint& a0, const ON_3dPoint& z0, const ON_3dPoint& side0, const ON_3dPoint& p)
{
    const ON_3dPoint a = onPlane(b, face, a0), z = onPlane(b, face, z0), side = onPlane(b, face, side0);
    Frame f;
    if (!frameOf(b, face, a, z, side, f)) return 0;
    const ON_3dVector w = p - a;
    // The part follows the cursor: above the face it rises (a valley, negative), below it sinks (a ridge, positive).
    return -std::atan2(w * f.n, std::abs(w * f.across)) * 180 / ON_PI;
}

FoldResult foldFace(const ON_Brep& b, int face, const ON_3dPoint& a0, const ON_3dPoint& z0, const ON_3dPoint& side0, double degrees,
                    bool bothSides, double tol)
{
    FoldResult out;
    const ON_3dPoint a = onPlane(b, face, a0), z = onPlane(b, face, z0), side = onPlane(b, face, side0);
    if (!flatSolid(b, tol, &out.why)) return out;
    Frame f;
    if (!frameOf(b, face, a, z, side, f)) {
        out.why = "Pick a flat face, and a fold line on it.";
        return out;
    }
    if (std::abs(degrees) < 1e-9) {
        out.why = "The angle must not be zero.";
        return out;
    }
    if (std::abs(degrees) >= 180) {
        out.why = "The angle must be less than 180 degrees.";
        return out;
    }
    FaceEditResult cut = splitPlanarFace(b, face, a, z, tol);
    if (cut.breps.size() != 1) {
        out.why = cut.why.empty() ? "The fold line does not cross the face." : cut.why;
        return out;
    }
    const ON_Brep& s = *cut.breps[0];
    // The corners of the face's parts lying off the line, by side; each part's corners turn.
    std::vector<ON_3dPoint> corners;
    for (int v = 0; v < s.m_V.Count(); ++v) corners.push_back(s.m_V[v].point);
    // Positive: the fold line becomes a ridge (the turned part's far side goes down, as a roof); negative: a valley.
    const double angle = -degrees * ON_PI / 180;
    auto onFace = [&](const ON_3dPoint& p) { return std::abs((p - a) * f.n) <= tol; };
    int turnedCount = 0;
    for (int fi = 0; fi < s.m_F.Count(); ++fi) {
        const ON_BrepFace& part = s.m_F[fi];
        const ON_BrepLoop* loop = part.OuterLoop();
        if (!loop) continue;
        ON_Plane pl;
        if (!part.SurfaceOf()->IsPlanar(&pl, tol) || std::abs(std::abs(pl.zaxis * f.n) - 1) > 1e-6) continue;
        std::vector<int> vis;
        ON_3dPoint centre(0, 0, 0);
        bool inPlane = true;
        for (int t = 0; t < loop->TrimCount(); ++t) {
            const int vi = loop->Trim(t)->m_vi[0];
            if (vi < 0) continue;
            vis.push_back(vi);
            centre += s.m_V[vi].point;
            inPlane = inPlane && onFace(s.m_V[vi].point);
        }
        if (vis.empty() || !inPlane) continue;
        centre /= double(vis.size());
        const double off = (centre - a) * f.across;
        if (std::abs(off) <= tol) continue;
        const bool picked = off > 0;
        if (!picked && !bothSides) continue;
        const ON_3dVector towards = picked ? f.across : -f.across;
        const double turn = bothSides ? angle / 2 : angle;
        for (int vi : vis) {
            const ON_3dPoint& p = s.m_V[vi].point;
            const ON_3dVector w = p - a;
            if ((w - (w * f.d) * f.d).Length() <= tol) continue;  // on the fold line
            corners[size_t(vi)] = turned(p, a, f, towards, turn);
        }
        ++turnedCount;
    }
    if (!turnedCount) {
        out.why = "The fold line does not divide the face.";
        return out;
    }
    MoveEdgesResult r = moveCorners(s, corners, tol, true);
    if (!r.brep) {
        out.why = r.why;
        return out;
    }
    out.brep = std::move(r.brep);
    return out;
}

}  // namespace dn
