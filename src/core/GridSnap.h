// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Grid and grid snap (docs/commands/grid_snap.md): a viewport's grid settings, kept in the 3dm the way openNURBS keeps
// them (the view's construction plane and its show switches); the snap of a point to the grid, Ortho at any angle step,
// and the steps dragged values keep to while Grid Snap is on.

#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/GridSettings.h"
#include "core/Gumball.h"

namespace dn {

// Into a 3dm view and back: ON_3dmConstructionPlane's grid spacing, snap spacing, line count (extents over spacing)
// and thick-line frequency, the view's construction grid and axes switches.
void gridToView(const GridSettings& g, ON_3dmView& view);
GridSettings gridFromView(const ON_3dmView& view);

// The grid's lines on each side of the middle: their offsets from it (0 left out, the axes go there) and whether each
// is a thick one.
std::vector<std::pair<double, bool>> gridLineOffsets(const GridSettings& g);

// `v` to the nearest whole number of `step` (as it was when step <= 0).
double stepped(double v, double step);
// Grid Snap: `p` moved to the nearest grid point of the plane (its u and v to whole steps; its height off the plane
// kept).
ON_3dPoint gridPoint(const ON_3dPoint& p, const ON_Plane& cplane, double step);
// Ortho with an angle step (degrees): `p` moved onto the nearest direction from `base`, in the plane, at a whole number
// of steps from the plane's x axis, as far along it as p is. 90 is the plain Ortho (along x or y).
ON_3dPoint orthoAnglePoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane, double angleDegrees);
// Grid Snap with Ortho on: `p` kept on the line from `base` through it, its distance from base a whole number of steps.
ON_3dPoint steppedAlong(const ON_3dPoint& base, const ON_3dPoint& p, double step);
// Grid Snap for a square (Rectangle with Ortho): its sides from `base` in the plane each a whole number of steps.
ON_3dPoint steppedFrom(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane, double step);

// A gumball drag's value kept to steps of `step` while Grid Snap is on (card decision 7): an arrow's or extrusion's
// distance, a centre or plane drag's move along each of its two axes. Scales and rotations are left as they are (the
// rotation snap has its own step).
GumballDrag steppedGumballDrag(const GumballShape& g, GumballPart part, const ON_Plane& cplane, GumballDrag d, double step);

// "Spacing 1, thick every 10, extents 100, snap 1" for messages.
std::string gridSummary(const GridSettings& g);

}  // namespace dn
