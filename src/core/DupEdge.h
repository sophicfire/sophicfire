// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DupEdge, DupBorder, DupFaceBorder (docs/commands/dup_edge.md): surface edges as curves.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The brep's naked edges (on one face only), joined where they meet: one curve per loop round an opening.
std::vector<std::unique_ptr<ON_Curve>> borderCurves(const ON_Brep& b, double tol);

// The boundary of one face: its outer loop and each hole, each joined into one closed curve.
std::vector<std::unique_ptr<ON_Curve>> faceBorderCurves(const ON_Brep& b, int face, double tol);

}  // namespace dn
