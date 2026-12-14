// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TextObject.h"

#include "core/ExtrudeSrf.h"
#include "core/SurfaceTools.h"

namespace dn {

std::vector<std::unique_ptr<ON_Geometry>> textGeometry(const TextRequest& r, double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    if (r.output == TextOutput::Curves) {
        for (const auto& c : r.loops)
            if (c) out.emplace_back(c->DuplicateCurve());
        return out;
    }
    std::vector<const ON_Curve*> curves;
    for (const auto& c : r.loops)
        if (c) curves.push_back(c.get());
    // Letters' outlines and their holes, nested: each piece a flat surface facing +z.
    PlanarSurfaces flat = planarSurfaces(curves, ON_3dVector::ZAxis, tol);
    if (flat.open || flat.selfCrossing) why = "Some outlines could not be filled.";
    for (auto& b : flat.breps) {
        if (r.output == TextOutput::Surfaces) {
            out.push_back(std::move(b));
            continue;
        }
        std::string w;
        auto solid = extrudeSurface(*b, ON_3dVector(0, 0, r.thickness), true, tol, w);
        if (solid) out.push_back(std::move(solid));
        else why = "Some letters could not be made solid.";
    }
    return out;
}

}  // namespace dn
