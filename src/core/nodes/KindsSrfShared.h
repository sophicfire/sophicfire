// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What the surface and intersect node files of batch 24 card J share (docs/commands/surface_intersect_nodes.md):
// reading surfaces, polysurfaces, curves and points out of inputs, boxes as polysurfaces, and handing breps on.
// Inside the core only; the kinds add themselves with addKindSource (KindsSrfAnalysis.cpp, KindsSrfFreeform.cpp,
// KindsSrfUtil.cpp, KindsIntersect.cpp).

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib::srfx {

// A kind with its library sentence (addKindDescription).
NodeKind described(NodeKind k, const char* sentence);

// The first face of a surface or polysurface (a warning on the first item when there are more), else an error.
const ON_BrepFace* faceIn(RunArgs& a, size_t input, std::shared_ptr<const ON_Brep>& keep, std::string& error);
// The surface's own (u, v) of normalized (nu, nv).
void ownUV(const ON_Surface& s, double nu, double nv, double& u, double& v);
// The frame at the face's own (u, v), its normal the way the face points.
ON_Plane faceFrame(const ON_BrepFace& f, double u, double v);
// A polysurface (a surface or extrusion as its brep), else an error naming the input.
const ON_Brep* brepIn(const Data& d, std::shared_ptr<const ON_Brep>& keep, std::string& error, const std::string& what);

// Every curve, polysurface (with surfaces and extrusions as breps) and point in a whole-list input.
std::vector<const ON_Curve*> curvesIn(const Data& d);
std::vector<const ON_Brep*> brepsIn(const Data& d, std::vector<std::shared_ptr<const ON_Brep>>& keep);
std::vector<ON_3dPoint> pointsIn(const Data& d);
Data indexData(const std::vector<int>& list);

// A box: a frame at one corner and its three sizes along the frame's axes.
struct BoxShape {
    ON_Plane plane = ON_Plane::World_xy;
    double x = 0, y = 0, z = 0;
    ON_3dPoint at(double u, double v, double w) const;  // normalized 0..1 along each side
    std::array<ON_3dPoint, 8> corners() const;          // bottom (w 0) counter-clockwise from the frame's origin, then top
    std::unique_ptr<ON_Brep> brep() const;              // null when flat
};
// A polysurface read as a box: six flat faces meeting square at eight corners gives its own frame; anything else gives
// its world-aligned bounding box (`exact` false).
bool boxOf(const ON_Geometry& g, BoxShape& out, bool& exact);
// A box from a plane and three ranges along its axes.
BoxShape boxOnPlane(const ON_Plane& p, const ON_Interval& x, const ON_Interval& y, const ON_Interval& z);

// The trim loops of a face as closed polygons in its (u, v), outer loop first, `n` samples per trim at least.
std::vector<std::vector<ON_2dPoint>> trimPolygons(const ON_BrepFace& f, int n = 24);
// Whether (u, v) lies in the face's trimmed part (even-odd over its loops).
bool insideTrims(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p);
// A point inside the face's trimmed part (its domain's middle when that is inside, else searched on a grid).
ON_3dPoint pointInside(const ON_BrepFace& f);

// Curves pulled onto a polysurface (each sample to its nearest face point), and the polysurface cut along them: one
// brep per region. `cut` false when no curve divided it. `pullAll` false: only the parts of the curves lying on it
// (within tolerance) cut; true: the whole curves are pulled onto it however far off. With `keepNear`, only the region
// nearest that point comes out.
std::vector<std::unique_ptr<ON_Brep>> splitWithCurves(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, double tol,
                                                      bool pullAll, bool& cut, std::string& warning,
                                                      ON_3dPoint keepNear = ON_3dPoint::UnsetPoint, int* offCurves = nullptr,
                                                      double* offBy = nullptr);
// (Card N-G1: `offCurves` counts the closed curves not on it all the way round, which cut no hole, and `offBy` how far off
// the farthest of their samples was.)

}  // namespace dn::nodes::kindlib::srfx
