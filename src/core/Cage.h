// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cage editing (docs/commands/cage_edit.md). A control object (a box cage, or a curve) holds captives: whenever the
// control changes (its points dragged, moved, turned, scaled) each captive is remade from the shape it had when caught,
// deformed the way the control has changed. The relationship rides on the geometry as DNURBS's own user data, so it is
// kept by undo and in the .3dm file (Rhino keeps the shapes as they are and ignores it).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;
using ObjectId = std::uint64_t;

// Whether the object controls captives: a cage (always), or a curve that has captives caught on it. For SelControls.
bool isControlObject(const Object& o);
bool isCage(const ON_Geometry& g);
// The control's lasting id (nil for none).
ON_UUID controlIdOf(const ON_Geometry& g);
// Whether a geometry can be caught: curves, surfaces and polysurfaces, meshes, points (not controls or clipping planes).
bool isCatchable(const ON_Geometry& g);
// Whether the object is caught by a control that is still there.
bool isCaptive(const Document& doc, const Object& o);

struct CageOptions {
    bool cplane = false;          // BoundingBox=CPlane: the box square to the construction plane, else to the world axes
    int points[3] = {4, 4, 4};    // control points along x, y, z
    int degree[3] = {3, 3, 3};
    bool preserve = false;        // Preserve=Yes: surfaces and curves get points added to follow the deformation closely
};

// A box cage round `box` (its corners on `frame`'s axes; padded when flat). Null when the box is not valid.
std::unique_ptr<ON_MorphControl> makeCage(const ON_BoundingBox& box, const ON_Plane& frame, const CageOptions& o);
// The box round `ids` in `frame`'s coordinates (world: ON_xy_plane), as world corners' box in that frame.
ON_BoundingBox boxIn(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& frame);

// Catches `captives` on the control (a cage or a curve; the control gets its lasting id when it has none). Objects that
// cannot be caught (other controls, clipping planes, annotations) are skipped; `why` says so. The number caught.
int catchOnControl(Document& doc, ObjectId control, const std::vector<ObjectId>& captives, bool preserve, std::string* why = nullptr);
// ReleaseFromCage: the objects keep their shapes and are no longer caught. The number released.
int release(Document& doc, const std::vector<ObjectId>& captives);
// SelCaptives: the shown captives of these controls.
std::vector<ObjectId> captivesOf(const Document& doc, const std::vector<ObjectId>& controls);
// ExtractOriginalCaptives: each captive as it was when caught, as a new object (its layer and look). The new ids.
std::vector<ObjectId> extractOriginals(Document& doc, const std::vector<ObjectId>& captives);

// What a captive becomes under a control geometry `control` (its id `controlId`): null when it is not caught by it.
std::unique_ptr<ON_Geometry> deformedCaptive(const ON_Geometry& captive, const ON_UUID& controlId, const ON_Geometry& control);
// For drawing a drag live: the captives of `controlId`'s object deformed by the control as `control` would be.
std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> captivesFollowing(const Document& doc, ObjectId control,
                                                                                       const ON_Geometry& changed);
// `ids` with the captives of the cages among them (a cage moved whole takes its captives with it, exactly).
std::vector<ObjectId> withCaptives(const Document& doc, const std::vector<ObjectId>& ids);
// `ids` without the captives whose control is among them (the user, 2026-11-14: a cage and its objects moved together
// came apart, the objects moved twice). Transforms skip those: the control moved takes them along.
std::vector<ObjectId> withoutCaptivesOfMoved(const Document& doc, const std::vector<ObjectId>& ids);

// Called by Document. Before a geometry is stored: a new object that copies a control gets an id of its own (`old` null);
// a replacing one keeps the old one's control id or captive data when it was made without them (a command that builds
// the geometry anew). After an object's geometry was replaced: a control's captives follow it; a captive changed by
// itself is caught again where it now is.
void cageBeforeStore(const Document& doc, const ON_Geometry* old, ON_Geometry& incoming);
void cageAfterReplace(Document& doc, ObjectId id);

// The cage's lines: its twelve edges (the faces of its parameter box).
std::vector<std::vector<ON_3dPoint>> cageLines(const ON_MorphControl& m);
// The same edges as curves (a straight one a line), for snapping to them.
std::vector<std::unique_ptr<ON_Curve>> cageEdgeCurves(const ON_MorphControl& m);

}  // namespace dn
