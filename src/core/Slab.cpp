// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Slab.h"

#include <cmath>

#include "core/CurveTools.h"
#include "core/ExtrudeSrf.h"
#include "core/Offset.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// c offset by d in plane pl (d = 0: c itself); one curve, closed as c is, or nothing. Free-form stretches
// are fitted within a thousandth of the thickness (not the model tolerance: on a long wall that takes
// hundreds of spans for a difference nobody sees), with their knots spread evenly where that fits.
std::unique_ptr<ON_Curve> offsetOne(const ON_Curve& c, const ON_Plane& pl, double d, double thickness, double tol, std::string& why)
{
    if (std::abs(d) <= tol) return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
    OffsetResult o = offsetCurve(c, pl, d, OffsetCorner::Sharp, tol, OffsetFit{std::abs(thickness) / 1000, true});
    if (o.curves.size() != 1 || o.curves[0]->IsClosed() != c.IsClosed()) {
        why = "That is too thick: the other side would vanish or cross itself.";
        return nullptr;
    }
    return std::move(o.curves[0]);
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> slabOutline(const ON_Curve& c, double thickness, bool bothSides, const ON_Plane& cplane,
                                                   double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!(std::abs(thickness) > tol)) {
        why = "The thickness must not be zero.";
        return out;
    }
    ON_Plane pl;
    if (!offsetPlane(c, cplane, tol, pl)) {
        why = "The curve must lie in a plane.";
        return out;
    }
    const double d1 = bothSides ? 0.5 * thickness : 0.0, d2 = bothSides ? -0.5 * thickness : thickness;
    auto a = offsetOne(c, pl, d1, thickness, tol, why);
    auto b = offsetOne(c, pl, d2, thickness, tol, why);
    if (!a || !b) return out;
    if (c.IsClosed()) {
        out.push_back(std::move(a));
        out.push_back(std::move(b));
        // The two rings must not run into each other.
        std::vector<const ON_Curve*> ptrs{out[0].get(), out[1].get()};
        auto ps = planarSurfaces(ptrs, pl.zaxis, tol);
        if (ps.breps.size() != 1 || ps.breps[0]->m_L.Count() != 2) {
            why = "That is too thick: the inner side would vanish or cross itself.";
            out.clear();
        }
        return out;
    }
    // One side, across the end, back along the other side, across the start.
    ON_PolyCurve outline;
    b->Reverse();
    const ON_3dPoint aEnd = a->PointAtEnd(), bStart = b->PointAtStart(), bEnd = b->PointAtEnd(), aStart = a->PointAtStart();
    outline.Append(a.release());
    outline.Append(new ON_LineCurve(aEnd, bStart));
    outline.Append(b.release());
    outline.Append(new ON_LineCurve(bEnd, aStart));
    out.emplace_back(outline.DuplicateCurve());
    return out;
}

SlabResult slab(const ON_Curve& c, double thickness, bool bothSides, double height, const ON_Plane& cplane, double tol)
{
    SlabResult r;
    if (!(std::abs(height) > tol)) {
        r.why = "The height must not be zero.";
        return r;
    }
    auto outline = slabOutline(c, thickness, bothSides, cplane, tol, r.why);
    if (outline.empty()) return r;
    ON_3dVector up = cplane.zaxis;
    up.Unitize();
    std::vector<const ON_Curve*> ptrs;
    for (const auto& o : outline) ptrs.push_back(o.get());
    auto faces = planarSurfaces(ptrs, up, tol);
    if (faces.breps.size() != 1) {
        r.why = "The outline could not be filled.";
        return r;
    }
    std::string why;
    auto b = extrudeSurface(*faces.breps[0], height * up, true, tol, why);
    if (!b || !b->IsSolid()) {
        r.why = why.empty() ? "The slab could not be made." : why;
        return r;
    }
    if (b->SolidOrientation() == -1) b->Flip();
    r.brep = std::move(b);
    return r;
}

}  // namespace dn
