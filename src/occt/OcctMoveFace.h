// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveFace on solids with curved faces (batch 19, docs/commands/move_face.md 第 7 节): the brep is turned into an OCCT
// shape (OcctConvert), the chosen faces offset along their normals by their own distances with the others kept
// (BRepOffset_MakeOffset with SetOffsetOnFace, the neighbours extended or cut back by intersection), checked by OCCT and
// brought back. The core does not link OCCT: the program installs this with dn::setFaceOffsetting.

#include "core/MoveFace.h"

namespace dn::occt {

// Never throws.
MoveFacesResult offsetFaces(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol);

// dn::setFaceOffsetting(offsetFaces).
void installFaceOffsetting();

}  // namespace dn::occt
