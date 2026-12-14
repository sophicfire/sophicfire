// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MatchSrf (docs/commands/match_srf.md): a surface's edge moved onto another edge, smoothly.

#include <memory>
#include <string>

#include "core/Blend.h"
#include "opennurbs.h"

namespace dn {

// Why this edge's surface cannot be changed; empty when it can.
std::string matchEdgeRefusal(const ON_Brep& b, int edge);

// `b` with the edge moved onto `targetEdge` of `target`, to the given continuity. `added`: control points added
// along the edge. Null with `why` when it cannot be done.
std::unique_ptr<ON_Brep> matchSurface(const ON_Brep& b, int edge, const ON_Brep& target, int targetEdge, Continuity continuity,
                                      double tol, int& added, std::string& why);

}  // namespace dn
