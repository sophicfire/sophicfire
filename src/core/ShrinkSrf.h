// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShrinkTrimmedSrf, ShrinkTrimmedSrfToEdge (docs/commands/shrink_trimmed_srf.md): a trimmed face's surface cut down
// to the part its trims use; the shape, trims and edges stay.

#include <memory>

#include "opennurbs.h"

namespace dn {

struct ShrinkResult {
    std::unique_ptr<ON_Brep> brep;  // null when no face shrank
    int faces = 0;                  // faces shrunk
    int before = 0, after = 0;      // control points of those faces' surfaces
};

// Each trimmed face's surface cut to the box its trims take in (u, v): out to the nearest knots outside it (so the
// control points kept are the very ones there were), or with `toEdge` right on it.
ShrinkResult shrinkTrimmedFaces(const ON_Brep& b, bool toEdge);

}  // namespace dn
