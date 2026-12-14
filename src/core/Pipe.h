// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Pipe (docs/commands/pipe.md): a round pipe along a curve, as a solid (flat or round ends) or an open surface.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class PipeCap { None, Flat, Round };

struct PipeResult {
    std::unique_ptr<ON_Brep> brep;  // null when nothing could be made (see error)
    std::string error;
    std::string warning;  // e.g. the radius is larger than the path's bend somewhere
};

// `radii`: (point near the path, radius) pairs; the first and last are usually the path's ends. A closed
// path makes a ring and `cap` is not used.
PipeResult makePipe(const ON_Curve& path, const std::vector<std::pair<ON_3dPoint, double>>& radii, PipeCap cap, double tol);

}  // namespace dn
