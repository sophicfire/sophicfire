// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtrudeSrf (docs/commands/extrude_srf.md): surfaces and polysurfaces swept straight into solids.

#include <memory>
#include <optional>
#include <string>

#include "opennurbs.h"

namespace dn {

// The normal of a surface or polysurface whose faces all lie in one plane (the side its first face
// shows, i.e. with the face's reversal applied); nothing when it is not flat.
std::optional<ON_3dVector> planarNormal(const ON_Brep& b, double tol);

// `b` swept along `v`. With `solid`: its open edges give side faces, and the moved copy closes it into
// a solid with outward normals. Without: only the side faces (an open wall). Null when nothing can be
// made; `why` then says why (for instance a closed solid, which has no open edges to sweep).
std::unique_ptr<ON_Brep> extrudeSurface(const ON_Brep& b, const ON_3dVector& v, bool solid, double tol, std::string& why);

// ExtrudeSrf face ToBoundary (docs/commands/extrude_face_to_boundary.md): a flat face swept along its normal (or, the
// boundary lying behind it, the other way) until it meets `boundary` (a surface, polysurface or solid), as a solid whose
// far side follows the boundary. Null, with `why`, when the boundary does not cover the whole face or crosses it.
// `sense` (if given): +1 when it grew along the face's normal, -1 when backwards.
std::unique_ptr<ON_Brep> extrudeToBoundary(const ON_Brep& face, const ON_Brep& boundary, double tol, std::string& why, int* sense = nullptr);

}  // namespace dn
