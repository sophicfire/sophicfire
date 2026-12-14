// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetFace, DraftFace and Thicken with OCCT (batch 25, docs/commands/offset_draft_thicken.md). The brep is turned into
// an OCCT shape (OcctConvert), worked on, checked by OCCT and brought back. The core does not link OCCT: the program installs these with dn::setFaceOps (installFaceOps).

#include "core/FaceOps.h"

namespace dn::occt {

// The faces offset, each its own distance (BRepOffset_MakeOffset, the others kept; neighbours extended or cut back by
// intersection), B-spline faces and edges first made analytic when that is what it takes; a face that would turn inside
// out is refused. Never throws.
MoveFacesResult offsetFacesOcct(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol);

// The faces drafted (BRepOffsetAPI_DraftAngle). Faces OCCT can draft are planes, cylinders and cones: B-spline faces that
// are really one of those are given that surface first. Never throws.
MoveFacesResult draftFacesOcct(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& pull, const ON_Plane& neutral,
                               double angle, double tol);

// The open brep thickened into a closed solid (BRepOffset_MakeOffset with thickening). Never throws.
MoveFacesResult thickenOcct(const ON_Brep& b, double thickness, int side, double tol);

// dn::setFaceOps(offsetFacesOcct, draftFacesOcct, thickenOcct).
void installFaceOps();

}  // namespace dn::occt
