// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtrudeSrf.h"

#include <algorithm>
#include <cmath>

#include "core/Boolean.h"
#include "core/Meshing.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

std::optional<ON_3dVector> planarNormal(const ON_Brep& b, double tol)
{
    if (b.m_F.Count() == 0) return std::nullopt;
    ON_Plane first;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BrepFace& f = b.m_F[i];
        ON_Plane plane;
        if (!f.IsPlanar(&plane, tol)) return std::nullopt;
        if (i == 0) {
            first = plane;
            if (f.m_bRev) first.Flip();
            continue;
        }
        // Same plane: parallel normals and a point of this face on the first plane.
        if (std::abs(std::abs(plane.zaxis * first.zaxis) - 1) > 1e-9) return std::nullopt;
        if (std::abs(first.DistanceTo(plane.origin)) > tol) return std::nullopt;
    }
    return first.zaxis;
}

std::unique_ptr<ON_Brep> extrudeSurface(const ON_Brep& b, const ON_3dVector& v, bool solid, double tol, std::string& why)
{
    if (v.Length() <= tol) {
        why = "The distance must not be zero.";
        return nullptr;
    }
    if (b.IsSolid()) {
        why = "A closed solid has no open edges to extrude.";
        return nullptr;
    }
    if (solid) {
        auto r = extrudeBrep(b, v, tol);
        if (!r || !r->IsSolid()) {
            why = "The extrusion could not be closed into a solid.";
            return nullptr;
        }
        return r;
    }
    // Only the walls: extrude without a cap, then drop the original faces (they come first).
    auto r = std::make_unique<ON_Brep>(b);
    const int original = r->m_F.Count();
    const ON_LineCurve path(ON_3dPoint::Origin, ON_3dPoint::Origin + v);
    if (!ON_BrepExtrude(*r, path, false) || r->m_F.Count() == original) {
        why = "No side faces could be made.";
        return nullptr;
    }
    for (int i = 0; i < original; ++i) r->DeleteFace(r->m_F[i], true);
    r->Compact();
    if (!r->IsValid() || r->m_F.Count() == 0) {
        why = "No side faces could be made.";
        return nullptr;
    }
    return r;
}

std::unique_ptr<ON_Brep> extrudeToBoundary(const ON_Brep& face, const ON_Brep& boundary, double tol, std::string& why, int* senseOut)
{
    const auto n = planarNormal(face, tol);
    if (!n) {
        why = "Only flat faces are extruded to a boundary.";
        return nullptr;
    }
    if (!intersectBreps(face, boundary, tol).curves.empty()) {
        why = "The boundary crosses the face itself.";
        return nullptr;
    }
    ON_BoundingBox box = face.BoundingBox();
    box.Union(boundary.BoundingBox());
    const double far = 2 * box.Diagonal().Length() + 1;
    // A point on the face, just inside the sweep (a display triangle's middle lies on the face even when it is trimmed).
    const DisplayMesh m = meshBrep(face);
    if (m.faces.empty()) {
        why = "The face could not be read.";
        return nullptr;
    }
    const auto& f0 = m.faces[0];
    const ON_3dPoint onFace = (ON_3dPoint(m.vertices[size_t(f0[0])]) + ON_3dPoint(m.vertices[size_t(f0[1])]) + ON_3dPoint(m.vertices[size_t(f0[2])])) / 3;
    std::string lastWhy;
    for (int sense : {1, -1}) {
        const ON_3dVector dir = double(sense) * *n;
        std::string w;
        auto prism = extrudeSurface(face, far * dir, true, tol, w);
        if (!prism) {
            lastWhy = w;
            continue;
        }
        BooleanResult cut = booleanSplit(*prism, boundary, tol);
        if (!cut.meet) continue;  // nothing that way
        if (!cut.error.empty() || cut.breps.size() < 2) {
            why = "The boundary does not cover the whole face.";
            return nullptr;
        }
        const ON_3dPoint inside = onFace + std::max(1e-3 * far, 10 * tol) * dir;
        for (auto& piece : cut.breps) {
                if (!insideSolid(*piece, inside)) continue;
            // It must stop at the boundary, not run on to the end of the sweep.
            if (insideSolid(*piece, onFace + 0.98 * far * dir)) {
                why = "The boundary does not cover the whole face.";
                return nullptr;
            }
            if (senseOut) *senseOut = sense;
            return std::move(piece);
        }
        why = "The boundary does not cover the whole face.";
        return nullptr;
    }
    why = lastWhy.empty() ? "The boundary is not in front of the face or behind it." : lastWhy;
    return nullptr;
}

}  // namespace dn
