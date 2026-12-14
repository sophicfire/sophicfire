// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FoldFace (docs/commands/fold_face.md): a flat face of a flat-faced solid cut along a line, and the part on one side
// turned about that line (both parts, half each, with bothSides); the faces round it follow as SolidPtOn remakes them.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct FoldResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused
    std::string why;
};

// `face` of `b` folded along the line through a and z (pressed onto the face's plane, carried to its edges); `side`: a point on the part that
// turns. `degrees` positive: the fold line becomes a ridge (the part's far side goes down, as a roof); negative: a valley
// (its far side rises).
FoldResult foldFace(const ON_Brep& b, int face, const ON_3dPoint& a, const ON_3dPoint& z, const ON_3dPoint& side, double degrees,
                    bool bothSides, double tol);

// The angle (degrees) a cursor at p gives: the part turned to follow it (above the face: negative, below: positive).
double foldAngleAt(const ON_Brep& b, int face, const ON_3dPoint& a, const ON_3dPoint& z, const ON_3dPoint& side, const ON_3dPoint& p);

}  // namespace dn
