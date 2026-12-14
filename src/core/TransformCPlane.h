// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 19 (docs/commands/solid_split_transform.md): the sums behind ScaleByPlane, ScalePositions, RemapCPlane,
// NudgeCPlane, MPlane and AutoAlignCPlane, kept apart from the commands and the window so they can be tested alone.

#include <functional>
#include <optional>

#include "core/Document.h"

namespace dn {

// ScaleByPlane: `fx` along the plane's x and `fy` along its y, about its origin; along its normal nothing changes.
ON_Xform scaleByPlaneXform(const ON_Plane& plane, double fx, double fy);
// ScalePositions: the move that takes an object whose bounding box is centred at `centre` to where scaling that centre
// by `factor` about `origin` puts it (the object keeps its size).
ON_Xform scalePositionMove(const ON_3dPoint& centre, const ON_3dPoint& origin, double factor);
// The centre of an object's bounding box (unset when it has none).
ON_3dPoint objectCentre(const Document& doc, ObjectId id);
// RemapCPlane: what takes objects from where they sit on `from` to the same place on `to`.
ON_Xform remapXform(const ON_Plane& from, const ON_Plane& to);
// NudgeCPlane: the plane moved `distance` along its own axis (0 x, 1 y, 2 z).
ON_Plane nudgedCPlane(const ON_Plane& plane, int axis, double distance);
// MPlane: a plane written in a frame's own coordinates, and put back in the world from them. A plane kept in an object's
// frame (Object::frame, moved and turned with the object) follows it.
ON_Plane planeInFrame(const ON_Plane& world, const ON_Plane& frame);
ON_Plane planeFromFrame(const ON_Plane& local, const ON_Plane& frame);
// The two planes are the same (origin and axes within `tol`).
bool samePlane(const ON_Plane& a, const ON_Plane& b, double tol = 1e-9);

// AutoAlignCPlane: whether the construction plane follows the selection, and whether it stays once nothing planar is
// selected (Sticky). Kept on this Mac by the window; off when first used (decision 6 of the card).
struct AutoAlignCPlaneSettings {
    bool enabled = false;
    bool sticky = false;
};
AutoAlignCPlaneSettings& autoAlignCPlane();
// Called whenever the command changes the settings (the window saves them and aligns at once).
std::function<void()>& onAutoAlignCPlaneChanged();
// The plane the selection gives: exactly one object selected that is a planar curve (not a straight line) or a planar
// surface of one face; through its middle, its normal on the side of `now`'s, x as near `now`'s as can be. Nothing for
// anything else.
std::optional<ON_Plane> autoAlignPlane(const Document& doc, const ON_Plane& now);

}  // namespace dn
