// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtendSrf (docs/commands/extend_srf.md): a surface grown past one of its edges, along its own formula.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

// Why this edge cannot be extended; empty when it can.
std::string extendRefusal(const ON_Brep& b, int edge);
// The point of the surface at the middle of the edge.
ON_3dPoint extendEdgeMiddle(const ON_Brep& b, int edge);
// The surface grown past the edge by `distance`, measured along the surface from the edge's middle. The part
// that was there keeps its shape exactly. Null, with `why`, when it cannot be done.
std::unique_ptr<ON_Brep> extendSurface(const ON_Brep& b, int edge, double distance, std::string& why);

}  // namespace dn
