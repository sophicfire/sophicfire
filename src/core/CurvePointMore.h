// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Silhouette, PointGrid, MarkFoci, DrapePt, DupMeshEdge, ExtendDynamic, PointCloudSection and PointCloudContour
// (docs/commands/curve_point_more.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// How a viewport looks at the model: along `forward` (a parallel view), or from `eye` (a perspective one).
struct SightLine {
    bool perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;
    ON_3dVector forward = -ON_3dVector::ZAxis;  // unit
    // The unit direction from `p` back to the viewer.
    ON_3dVector toViewer(const ON_3dPoint& p) const;
};

// ---- Silhouette
// The outline of a surface, polysurface, mesh or SubD as seen along the sight line: the mesh edges between a face
// turned to the viewer and one turned away, and the open edges. On a surface each point is moved onto the true
// outline (where the surface turns edge-on); the runs are cut at corners and fitted, each piece within `tol`. Empty
// when the object has no faces.
std::vector<std::unique_ptr<ON_Curve>> silhouetteCurves(const ON_Geometry& g, const SightLine& sight, double tol);

// ---- PointGrid
// rows x columns points in `plane`'s directions from `base`: columns along x `dx` apart, rows along y `dy` apart.
std::vector<ON_3dPoint> pointGrid(const ON_Plane& plane, const ON_3dPoint& base, int rows, int columns, double dx,
                                  double dy);

// ---- MarkFoci
struct ConicFoci {
    std::string kind;              // "ellipse", "circle", "parabola", "hyperbola"; empty when not a conic
    std::vector<ON_3dPoint> foci;  // two for an ellipse or hyperbola, one for a circle (its centre) or parabola
};
// The conic a flat curve lies on (within `tol`), and its foci.
ConicFoci conicFoci(const ON_Curve& c, double tol);

// ---- DrapePt
// A grid of points `spacing` apart over the rectangle (corners a and b, in `plane`), each dropped along the sight line
// onto the first of `targets` (surfaces, polysurfaces, meshes, SubDs) it meets as seen from the viewer. Points that
// meet nothing are left out (`missed` counts them).
std::vector<ON_3dPoint> drapePoints(const std::vector<std::shared_ptr<const ON_Geometry>>& targets, const ON_Plane& plane,
                                    const ON_3dPoint& a, const ON_3dPoint& b, const SightLine& sight, double spacing,
                                    double tol, int* missed = nullptr);

// ---- DupMeshEdge
enum class MeshEdges { Naked, Unwelded, All };
// The mesh's edges of that kind joined into polylines (closed where a run comes back to where it started).
// Naked: used by one face; Unwelded: where the faces on either side do not share their vertices (and naked ones).
std::vector<std::unique_ptr<ON_Curve>> meshEdgeCurves(const ON_Mesh& m, MeshEdges kind);

// ---- ExtendDynamic
enum class ExtendKind { Smooth, Line, Arc };
// `c` made `length` longer at its end (atEnd) or start: Smooth carries the curve's own end piece on (a line stays a
// line, an arc an arc); Line adds a straight piece along the end's tangent; Arc an arc of the end's curvature. Null,
// with `why`, for a closed curve or a length not above 0.
std::unique_ptr<ON_Curve> extendByLength(const ON_Curve& c, bool atEnd, double length, ExtendKind kind, double tol,
                                         std::string& why);
// How far along the end's tangent `p` lies past the end (what dragging to `p` extends by); 0 when behind it.
double extensionToward(const ON_Curve& c, bool atEnd, const ON_3dPoint& p);

// ---- PointCloudSection, PointCloudContour
// The average distance from a point of the cloud to its nearest neighbour (from a sample of up to 2000 points).
double averageSpacing(const ON_PointCloud& c);
struct CloudSection {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    int breaks = 0;  // places a run stopped because the points there were too far apart
    int points = 0;  // cloud points within the slab
};
// The cloud's points within thickness / 2 of `plane`, laid on it and joined in order into smooth curves; a run stops
// where the next point is more than three times `spacing` (the cloud's average spacing) away.
CloudSection cloudSection(const ON_PointCloud& c, const ON_Plane& plane, double thickness, double spacing);
// The distances along `dir` (unit) from `base` of planes `interval` apart that cross the cloud.
std::vector<double> cloudContourOffsets(const ON_PointCloud& c, const ON_3dPoint& base, const ON_3dVector& dir,
                                        double interval);

}  // namespace dn
