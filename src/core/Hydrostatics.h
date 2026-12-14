// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Hydrostatics (docs/commands/analysis_annotation.md): a closed hull's figures below a horizontal waterline (z = level).
// The hull is meshed; only the triangles under water are integrated (the divergence theorem with fields that vanish on
// the water plane, so the plane's own cut need not be built). Lengthwise is along world X, across along world Y.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct HydrostaticsResult {
    bool ok = false;
    std::string why;  // when not ok: "the hull lies above the water" ...
    double volume = 0;
    ON_3dPoint buoyancy = ON_3dPoint::Origin;  // centre of the volume under water
    double wettedArea = 0;
    double waterplaneArea = 0;
    ON_3dPoint flotation = ON_3dPoint::Origin;  // centre of the waterplane
    double length = 0, beam = 0, draft = 0;     // of the waterline; draft from the lowest point
    double keel = 0;                            // z of the lowest point (K)
    double inertiaTransverse = 0, inertiaLongitudinal = 0;  // second moments of the waterplane about its centre
    double bmTransverse = 0, bmLongitudinal = 0, kb = 0, kmTransverse = 0, kmLongitudinal = 0;
    double midshipArea = 0;  // the section under water at the middle of the waterline length
    double cb = 0, cw = 0, cm = 0, cp = 0;  // block, waterplane, midship and prismatic coefficients
    std::vector<std::vector<ON_3dPoint>> waterline;  // segments where the hull meets the water
};

// Closed meshes (each turned so its own volume comes out positive), taken together.
HydrostaticsResult hydrostatics(const std::vector<ON_Mesh>& hulls, double level);
// The report in lines, lengths in `unit` ("mm").
std::string hydrostaticsText(const HydrostaticsResult& r, const std::string& unit);

}  // namespace dn
