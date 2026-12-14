// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Selecting by area and by volume, and chains of curves (docs/commands/area_select.md).
//
// The area selections judge what lies where as the view shows it, like a box selection: an object's drawn lines are
// projected by the view and tested against a region on screen. SelVolumeSphere judges in 3D.

#include <vector>

#include "core/Document.h"
#include "core/Make2D.h"
#include "core/Picking.h"

namespace dn {

// How a view projects the model: across `right` and `up` (a perspective view divides by the distance along `forward`).
// The numbers are drawing units, not pixels: only where things lie against each other matters here. Points behind a
// perspective eye come out not finite (off the view).
Projector viewProjector(const Make2DView& view);
// The world point that projects to `s`, at the depth of `depth` (a point on the plane across the view through it).
ON_3dPoint viewUnproject(const Make2DView& view, const ON_2dPoint& s, const ON_3dPoint& depth);

// The objects inside a region on screen. `inside` says whether a projected point is in the region; `crosses` whether a
// projected segment crosses the region's outline. A window takes the objects wholly inside (every drawn point in, no
// segment crossing out); a crossing selection those with any point inside or any segment crossing. Hidden and locked
// objects and those in `skip` are left out.
std::vector<ObjectId> pickInRegion(const Document& doc, const Projector& project,
                                   const std::function<bool(const ON_2dPoint&)>& inside,
                                   const std::function<bool(const ON_2dPoint&, const ON_2dPoint&)>& crosses, bool crossing,
                                   const std::vector<ObjectId>& skip = {});

// Inside one of these polygons (closed or not: the last point joins the first), by the even-odd rule.
std::vector<ObjectId> pickInPolygons(const Document& doc, const Projector& project,
                                     const std::vector<std::vector<ON_2dPoint>>& polygons, bool crossing,
                                     const std::vector<ObjectId>& skip = {});
// Inside the circle on screen round `center`.
std::vector<ObjectId> pickInCircle(const Document& doc, const Projector& project, const ON_2dPoint& center, double radius,
                                   bool crossing);
// Crossed by the open polyline on screen (SelFence).
std::vector<ObjectId> pickByFence(const Document& doc, const Projector& project, const std::vector<ON_2dPoint>& fence);
// Inside the sphere, in 3D (SelVolumeSphere): a window those with every drawn point inside, a crossing selection those
// with any drawn point inside or a drawn segment passing through it.
std::vector<ObjectId> pickInSphere(const Document& doc, const ON_3dPoint& center, double radius, bool crossing);
// Inside the pipe round `axis` (SelVolumePipe, docs/commands/select_keys_more.md): those whose every drawn point (and the
// middle of each drawn segment) lies within `radius` of the curve; past an open curve's ends the pipe is rounded off.
// `skip` (the curve itself) is passed over.
std::vector<ObjectId> pickInPipe(const Document& doc, const ON_Curve& axis, double radius, const std::vector<ObjectId>& skip = {});

// SelChain: the curves joined end to end with `start` (ends within `tolerance`), `start` first. At a fork, `tangency`
// follows only the branch that goes on most smoothly; otherwise every branch is followed.
std::vector<ObjectId> curveChain(const Document& doc, ObjectId start, bool tangency, double tolerance);

}  // namespace dn
