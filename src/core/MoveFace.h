// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveFace (docs/commands/move_face.md): faces of a closed solid bounded by planes moved; the faces next to them
// lengthen or shorten to meet them, and it stays a closed solid.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MoveFacesResult {
    std::unique_ptr<ON_Brep> brep;  // null when it could not be done
    std::string why;
};
// `faces` of `b` moved by `move`; `alongNormal`: each by the part of `move` along its own outward normal. `b` must be a
// closed solid of plane faces and straight edges, three faces at every corner.
// Batch 19 (docs/commands/move_face.md 第 7 节): a solid that is not of that kind (curved faces, curved edges, more
// faces at a corner) is handed, along the normal, to the face offsetting the program installs (OCCT's): each face moved
// by the part of `move` along its outward normal at its middle, the faces next to it extended or cut back to meet it.
// Without it (or with Direction Free) such a solid is refused with the reason.
MoveFacesResult moveFaces(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& move, bool alongNormal, double tol);

// Batch 25 (docs/commands/direct_pick_drag.md): faces of a solid bounded by planes (as moveFaces asks) given new planes
// (normal out), the other faces keeping theirs; each corner goes where its three planes now meet. A face pushed along its
// normal, turned about a line in it, or moved: whatever plane it is given. Refused (with the reason) as moveFaces is.
MoveFacesResult movePlanes(const ON_Brep& b, const std::vector<std::pair<int, ON_Plane>>& planes, double tol);
// Whether `b` is a solid the planar way takes (closed, plane faces, straight edges, three faces at every corner).
bool planarSolid(const ON_Brep& b, double tol, std::string* why = nullptr);

// The face offsetting: `faces` of the closed solid `b`, face faces[i] moved `distances[i]` along its outward normal
// (negative: inwards). Installed by a program built with OCCT (src/occt/OcctMoveFace.cpp); none in the core.
using FaceOffsetting =
    std::function<MoveFacesResult(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol)>;
void setFaceOffsetting(FaceOffsetting f);
bool faceOffsettingAvailable();
// A face's outward normal at the middle of its trimmed area (a planar face: its plane's).
ON_3dVector outwardNormal(const ON_Brep& b, int face);

// MoveFace ToBoundary (docs/commands/move_face_to_boundary.md): flat `faces` of the solid `b` moved onto `boundary`: the
// piece between each face and the boundary added (the boundary outside) or taken away (inside); then the faces either
// side of the old faces' edges that now lie in one plane are merged. Any solid whose faces picked are flat.
MoveFacesResult moveFacesToBoundary(const ON_Brep& b, const std::vector<int>& faces, const ON_Brep& boundary, double tol);

// Shell (docs/commands/shell.md): `b` hollowed with walls `thickness` thick inside it, the faces `open` taken away
// (openings, a rim of wall round each). No openings: a closed hollow (a sealed cavity inside). Same solids as moveFaces.
MoveFacesResult shellSolid(const ON_Brep& b, const std::vector<int>& open, double thickness, double tol);

}  // namespace dn
