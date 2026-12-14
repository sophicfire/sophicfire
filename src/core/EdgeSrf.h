// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EdgeSrf (docs/commands/edge_srf.md): a surface whose edges are 2, 3 or 4 given curves.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct EdgeSrfResult {
    std::unique_ptr<ON_Brep> brep;  // one face
    std::string error;
};
// Two curves: the ruled surface between them (they need not touch). Three or four curves meeting end to
// end in a loop (any order, any direction): the Coons surface, its edges the curves, the inside blended
// from them; with three, one side shrinks to a point.
EdgeSrfResult edgeSurface(const std::vector<const ON_Curve*>& curves, double tol);

}  // namespace dn
