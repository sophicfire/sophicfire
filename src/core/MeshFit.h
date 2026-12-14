// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39N (docs/commands/batch39_plan.md): a mesh as a reference mass. Fitting planes, cylinders, spheres and cones to a
// region of a mesh (MeshFit), splitting a mesh into its big smooth regions and saying what each is like (MeshRegions),
// and aligning and sizing a mesh that came in at any size and turn (AlignReference). Least squares on the region's
// vertices (each weighted by its share of the region's area), refined with Levenberg-Marquardt; the errors are each
// vertex's distance to the fitted surface.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class FitShape { Plane, Sphere, Cylinder, Cone };
const char* fitShapeName(FitShape s);
std::optional<FitShape> fitShapeNamed(const std::string& name);  // "plane", "cyl" ... (any case, a start of the name)

struct ShapeFit {
    FitShape shape = FitShape::Plane;
    bool valid = false;        // the fit came out (a cone that is really a cylinder, a huge radius ...: not valid)
    std::string invalidWhy;
    ON_3dPoint origin;         // plane: the region's centre on it; sphere: centre; cylinder: on the axis at `from`; cone: apex
    ON_3dVector axis;          // plane: normal; cylinder and cone: axis (cone: from the apex toward the region)
    double radius = 0;         // sphere, cylinder; cone: at `from`
    double radius2 = 0;        // cone: at `to`
    double halfAngle = 0;      // cone, degrees
    double from = 0, to = 0;   // cylinder and cone: the region's extent along the axis (from `origin` for a cone: its apex)
    ON_3dPoint centre;         // the fitted part's middle (cylinder, cone: on the axis halfway)
    double meanError = 0, maxError = 0, rmsError = 0;
    double scale = 0;          // the length the errors are judged against (radius, or the region's size for a plane)
    std::vector<ON_3dPoint> outline;  // plane: the region's convex outline on it
    double relError() const { return scale > 0 ? rmsError / scale : 1e9; }
};

// How well a fit matches: "good" (rms within 1.5% of its scale), "rough" (within 5%), "poor".
const char* fitQuality(const ShapeFit& f);

// The faces of a region of `mesh`.
std::vector<int> meshFacesNear(const ON_Mesh& mesh, const ON_3dPoint& at, double radius);
std::vector<int> meshFacesInBox(const ON_Mesh& mesh, const ON_BoundingBox& box);
std::vector<int> meshFacesFacing(const ON_Mesh& mesh, const ON_3dVector& dir, double maxDegrees);
// From the face nearest `seed`, across edges where the (smoothed) normals turn less than `angleDegrees`.
std::vector<int> meshGrowRegion(const ON_Mesh& mesh, const ON_3dPoint& seed, double angleDegrees);
// Every smooth region (as meshGrowRegion from each face not yet taken), biggest area first.
std::vector<std::vector<int>> meshSmoothRegions(const ON_Mesh& mesh, double angleDegrees);
double meshFacesArea(const ON_Mesh& mesh, const std::vector<int>& faces);

ShapeFit fitMeshRegion(const ON_Mesh& mesh, const std::vector<int>& faces, FitShape shape);
// All four, best first: the lowest error, except that a simpler shape (plane, sphere, cylinder, cone) within 30% of it wins.
std::vector<ShapeFit> fitMeshRegionAll(const ON_Mesh& mesh, const std::vector<int>& faces);

// The fitted shape as a NURBS object: a trimmed plane (its outline), a closed cylinder or cone (capped) over the region's
// extent, a sphere. Null when it cannot be made.
std::unique_ptr<ON_Brep> brepOfFit(const ShapeFit& f);

// A fit in words: "cylinder: axis through (x, y, z) along (dx, dy, dz), radius 25.01, length 80 (z 0 to 80); mean error
// 0.05, max 0.21 (0.2% of the radius): good".
std::string fitText(const ShapeFit& f);

// ---- AlignReference
struct AlignRequest {
    std::string up = "+z";        // which of the object's directions points up now: +x, -x, +y, -y, +z, -z
    bool base = true;             // its bottom on the construction plane's height
    std::optional<ON_3dPoint> centre = ON_3dPoint::Origin;  // its box centre (x, y) moved over this point; none: kept
    std::string sizeAlong;        // "height", "length" (x), "width" (y), "longest" or empty: no scaling
    double size = 0;              // the length that extent gets
};
struct AlignResult {
    ON_Xform xf = ON_Xform::IdentityTransformation;
    double scale = 1;
    std::string turned;           // "none" or "+y up to +z: 90 degrees about x"
    ON_3dVector moved = ON_3dVector::ZeroVector;
    ON_BoundingBox before, after;
    std::string error;
};
// The one transform for the objects whose box (on the world axes) is `box`; `cplaneZ` the construction plane's height.
AlignResult alignTransform(const ON_BoundingBox& box, const AlignRequest& req, double cplaneZ,
                           const std::function<ON_BoundingBox(const ON_Xform&)>& boxAfter);

}  // namespace dn
