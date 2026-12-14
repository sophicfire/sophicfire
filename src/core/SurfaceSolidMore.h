// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Paraboloid, PlanarBoolean, SrfSeam, SplitRefitSurface, SetSurfaceTangent and UnrollSrfUV
// (docs/commands/surface_solid_more.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// --- Paraboloid --------------------------------------------------------------------------------------------------------
// A paraboloid of revolution: its vertex, the unit axis it opens along, the focal length (vertex to focus) and the
// depth of the end plane above the vertex. Its section is z = r² / (4 f) in the axis' frame.
struct ParaboloidShape {
    ON_3dPoint vertex = ON_3dPoint::Origin;
    ON_3dVector axis = ON_3dVector::ZAxis;
    double focal = 1, depth = 1;
    double radius() const;  // at the end plane
};
// From the focus, the way it opens, and a point on its rim (the end plane goes through that point): the paraboloid
// whose focus that is and which passes through the point (points equally far from the focus and the directrix plane).
// False when the point is on the axis (no rim) or the shape would be flat.
bool paraboloidFromFocus(const ON_3dPoint& focus, const ON_3dVector& dir, const ON_3dPoint& rim, ParaboloidShape& out);
// The profile in the plane of the axis and `side` (any direction across it): vertex to rim, a parabola (exact: one
// quadratic span).
std::unique_ptr<ON_NurbsCurve> paraboloidProfile(const ParaboloidShape& s, const ON_3dVector& side);
// The surface turned from the profile; with `solid`, the rim's flat end filled (a closed solid).
std::unique_ptr<ON_Brep> paraboloidBrep(const ParaboloidShape& s, bool solid, double tol, std::string& why);

// --- PlanarBoolean -----------------------------------------------------------------------------------------------------
// Flat regions in one plane, each as its loops (outline then holes, as closed curves).
struct FlatRegion {
    std::vector<std::shared_ptr<const ON_Curve>> loops;
};
enum class PlanarOp { Union, Intersection, Difference };
struct PlanarBooleanResult {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // trimmed planes (one per separate piece)
    double area = 0;                                // of all of them
    double offPlane = 0;                            // the farthest any input is from the first one's plane
    std::string why;
};
// The regions of a planar surface (a one-face brep that is flat): its outer loop and holes as curves. False if not.
bool flatRegionOfBrep(const ON_Brep& b, FlatRegion& out, ON_Plane* plane = nullptr);
// Union: inside any; Intersection: inside all; Difference: inside the first and none of the others. The result's
// normal points to `up`'s side. Refused (null breps and `why`) when the inputs are not in one plane within `tol`.
PlanarBooleanResult planarBoolean(const std::vector<FlatRegion>& regions, PlanarOp op, const ON_3dVector& up, double tol);

// --- SrfSeam -----------------------------------------------------------------------------------------------------------
// A closed surface (one untrimmed face closed in `dir`) with its seam moved to the isocurve through the surface point
// nearest `through`; only where its parameters start changes, not its shape. `dir` -1: the closed direction (u when
// closed both ways). Null with `why` when not closed or trimmed.
std::unique_ptr<ON_Brep> moveSurfaceSeam(const ON_Brep& b, int dir, const ON_3dPoint& through, std::string& why);
// The seam (the isocurve at the start of `dir`) of a one-face brep's surface, for showing it.
std::unique_ptr<ON_Curve> seamCurve(const ON_Brep& b, int dir);
// The nearest (u, v) of a one-face brep's surface in its NURBS form (the parameters SrfSeam and SplitRefitSurface use).
bool nurbsParamsAt(const ON_Brep& b, const ON_3dPoint& p, double& u, double& v);
// The direction a one-face brep's surface is closed in: 0 u, 1 v, 2 both, -1 neither.
int closedDirection(const ON_Brep& b);

// --- SplitRefitSurface -------------------------------------------------------------------------------------------------
struct SplitRefitOptions {
    int dir = 0;           // 0: the section runs between two u parameters; 1: v
    int pointCount = 6;    // control points across the section (in `dir`)
    int degree = 3;        // the section's degree in `dir` (the sides are raised to it when lower)
    int continuity = 1;    // 0 G0 (position), 1 G1 (tangent), 2 G2 (curvature) with the sides
};
struct SplitRefitResult {
    std::unique_ptr<ON_Brep> brep;
    double deviation = 0;  // the farthest the rebuilt section is from the old one
    int cvU = 0, cvV = 0;
    std::string why;
};
// The surface between parameters a and b of `dir` rebuilt with the options' points and degree; the sides keep their
// control points (raised in degree only when the section's degree is higher) and meet it with the continuity asked.
SplitRefitResult splitRefitSurface(const ON_Brep& b, double a, double b2, const SplitRefitOptions& o, double tol);

// --- SetSurfaceTangent -------------------------------------------------------------------------------------------------
struct SurfaceSide {
    int dir = 0;      // the surface direction across the edge (0 u, 1 v)
    bool end = false; // the edge at the end of that direction (else at its start)
};
// Which side of the face's untrimmed surface brep edge `edge` lies on. False if it is not a whole side.
bool edgeSide(const ON_Brep& b, int edge, SurfaceSide& side);
// The surface's tangent across that side (pointing out of the surface, unit), at the middle of the edge.
ON_3dVector outwardTangent(const ON_Brep& b, const SurfaceSide& side);
struct TangentResult {
    std::unique_ptr<ON_Brep> brep;
    bool raised = false;  // degree raised to 3 first, so the far side stays put
    std::string why;
};
// The second row of control points from the side moved so the surface leaves the edge along `outward` (each keeps its
// distance from the edge row). Turned by `angle` (radians) about the edge instead when `outward` is zero.
TangentResult setSurfaceTangent(const ON_Brep& b, const SurfaceSide& side, const ON_3dVector& outward, double tol);
ON_3dVector tangentTurned(const ON_Brep& b, const SurfaceSide& side, double angle);

// --- UnrollSrfUV -------------------------------------------------------------------------------------------------------
struct UnrollUVResult {
    std::unique_ptr<ON_Brep> brep;  // flat, in the world XY plane, beside the original
    double lengthU = 0, lengthV = 0;
    ON_Interval du, dv;
    ON_3dPoint corner;              // where (u0, v0) lands
    std::string why;
};
// The face laid out as a rectangle `lengthU` x `lengthV`: the average lengths of its u and v isocurves, (u, v) mapped
// straight onto it (trims kept). Its lower left corner at `corner`.
UnrollUVResult unrollSurfaceUV(const ON_Brep& b, const ON_3dPoint& corner, double tol);
// The averages alone (for placing it before making it).
void averageIsoLengths(const ON_Surface& s, double& lu, double& lv);
// A point of the surface carried onto the flat result.
ON_3dPoint unrolledPoint(const UnrollUVResult& r, double u, double v);
// A curve lying on (or near) the surface carried over: sampled, each sample taken to its (u, v), the samples fitted.
std::unique_ptr<ON_Curve> unrolledCurve(const UnrollUVResult& r, const ON_Surface& s, const ON_Curve& c, double tol);

}  // namespace dn
