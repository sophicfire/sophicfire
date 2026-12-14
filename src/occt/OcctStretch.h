// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 25 (docs/commands/direct_pick_drag.md): a solid stretched across a plane with OCCT (the part above the plane moved
// along its normal, the gap filled with the cut's own section, or a slab taken out), so a pushed face takes its fillets
// with it; and OCCT's Boolean for a push into another solid. The core does not link OCCT: the program installs both.

#include "core/DirectEdit.h"

namespace dn::occt {

// `b` cut by `cut`, the part on its normal's side moved `distance` along it. Checked: one valid closed solid whose
// volume grew (or shrank) by exactly the cut's area times the distance (else the sides were not straight there). Never
// throws.
MoveFacesResult stretchSolid(const ON_Brep& b, const ON_Plane& cut, double distance, double tol);

// Union, difference or intersection of two closed solids. Never throws.
std::vector<std::unique_ptr<ON_Brep>> booleanSolids(const ON_Brep& a, const ON_Brep& b, DirectBooleanOp op, double tol,
                                                    std::string& why);

// dn::setFaceStretching(stretchSolid), dn::setSolidBooleaning(booleanSolids).
void installDirectEdit();

}  // namespace dn::occt
