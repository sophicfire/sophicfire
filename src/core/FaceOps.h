// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetFace, DraftFace and Thicken (batch 25, docs/commands/offset_draft_thicken.md): the geometry is OCCT's, installed
// by a program built with it (src/occt/OcctFaceOps.cpp); the core does not link OCCT. Without it the commands are
// refused with the reason, and their buttons are greyed (faceOpsAvailable).

#include <functional>
#include <string>
#include <vector>

#include "core/MoveFace.h"  // MoveFacesResult
#include "opennurbs.h"

namespace dn {

// OffsetFace: faces[i] of the closed solid `b` moved distances[i] along its outward normal (negative: inwards), the
// faces next to them extended or cut back to meet them.
using FaceOffsetFn =
    std::function<MoveFacesResult(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol)>;
// DraftFace: `faces` of the closed solid `b` tilted by `angle` (radians) about where they meet the plane `neutral`;
// `pull` is the direction the part is drawn out of its mould. A positive angle leans the faces into the solid as they go
// along `pull` (a box drafted from its bottom gets smaller towards its top).
using FaceDraftFn = std::function<MoveFacesResult(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& pull,
                                                  const ON_Plane& neutral, double angle, double tol)>;
// Thicken: the open surface or polysurface `b` made a closed solid `thickness` thick: on the side its normals point to
// (side 1), the other (-1) or half on each (0).
using ThickenFn = std::function<MoveFacesResult(const ON_Brep& b, double thickness, int side, double tol)>;

void setFaceOps(FaceOffsetFn offset, FaceDraftFn draft, ThickenFn thicken);
// Whether the program installed them (built with OCCT).
bool faceOpsAvailable();
// The line shown when they are not ("OffsetFace needs DNURBS built with OCCT ...").
std::string faceOpsMissing(const std::string& command);
// Whether `command` is one of these (its button greyed without OCCT).
bool isFaceOpCommand(const std::string& command);

// Each of them; refused with the reason when not installed.
MoveFacesResult offsetFacesBy(const ON_Brep& b, const std::vector<int>& faces, double distance, double tol);
MoveFacesResult draftFaces(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& pull, const ON_Plane& neutral,
                           double angle, double tol);
MoveFacesResult thickenBrep(const ON_Brep& b, double thickness, int side, double tol);
// Card 58G: -1 when an open polysurface's normals point into the shape (Thicken's Out is then against them), else 1.
int thicknessSideFlip(const ON_Brep& b);

// A point in the middle of a face (its outer loop's middle in (u, v), on the surface) and the face's normal there, the
// face's reversal applied: outward on a closed solid, the way Dir shows on a surface.
struct FacePoint {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZAxis;
};
FacePoint faceMiddleNormal(const ON_Brep& b, int face);

}  // namespace dn
