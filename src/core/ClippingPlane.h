// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Clipping planes (docs/commands/clipping_planes.md): a rectangle standing for an endless plane that hides, in the
// viewports it is on in, everything on the side its normal points to. Kept as openNURBS's clipping plane surface, so
// Rhino reads it with the viewports it is on in.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;

// A viewport takes at most this many clipping planes at once (what the graphics card clips by).
constexpr int kMaxClippingPlanes = 8;

// Whether the geometry is a clipping plane.
bool isClippingPlane(const ON_Geometry& g);
const ON_ClippingPlaneSurface* asClippingPlane(const ON_Geometry& g);

// A clipping plane on `plane` (its normal: the side cut away), the rectangle from (x0, y0) to (x1, y1) in its
// coordinates, on in `viewports`.
ON_ClippingPlaneSurface makeClippingPlane(const ON_Plane& plane, double x0, double x1, double y0, double y1,
                                          const std::vector<ON_UUID>& viewports);
// The same plane switched on (or off) in one viewport; the others as they were.
std::unique_ptr<ON_ClippingPlaneSurface> withViewport(const ON_ClippingPlaneSurface& c, const ON_UUID& viewport, bool on);
bool isOnIn(const ON_ClippingPlaneSurface& c, const ON_UUID& viewport);

// What a viewport clips by: the plane equations of the shown clipping planes on in it (at most kMaxClippingPlanes, the
// first in the document), each kept where ValueAt(p) <= 0 (openNURBS's way round: the normal's side goes).
// `moved`: a clipping plane being dragged (the gumball) is taken where `xf` puts it.
std::vector<ON_PlaneEquation> activeClippingPlanes(const Document& doc, const ON_UUID& viewport,
                                                   const std::vector<std::uint64_t>& moved = {},
                                                   const ON_Xform& xf = ON_Xform::IdentityTransformation);
// Whether a point is cut away by any of them.
bool clippedAway(const std::vector<ON_PlaneEquation>& planes, const ON_3dPoint& p);
// The part of the segment a-b that is kept (all planes' kept sides together are convex: one piece at most). False when
// nothing of it is kept.
bool clipSegment(const std::vector<ON_PlaneEquation>& planes, ON_3dPoint& a, ON_3dPoint& b);

// How a clipping plane is drawn: its rectangle and, from its middle, an arrow along its normal (the side cut away).
std::vector<std::vector<ON_3dPoint>> clippingPlaneLines(const ON_ClippingPlaneSurface& c);

// SelClippingPlane / SelClippingPlaneInViewport: the selectable clipping planes (on in `viewport` only, when given).
std::vector<std::uint64_t> clippingPlanesIn(const Document& doc, const ON_UUID* viewport = nullptr);

}  // namespace dn
