// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OrientOnSrf (docs/commands/orient_on_srf.md): objects set on a face, their up along its normal.

#include "opennurbs.h"

namespace dn {

// The face's frame at p: origin p; z the face's outward normal there (flip: the other way); x along its u direction
// (square to the normal); then turned `degrees` about the normal. False where the face has no normal (a pole).
bool faceFrameAt(const ON_BrepFace& face, const ON_3dPoint& p, bool flip, double degrees, ON_Plane& out);

// The move taking `from` (the construction plane through the base point) onto the face's frame at p.
ON_Xform orientOnFace(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, bool flip, double degrees);

}  // namespace dn
