// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DraftAngle.h"

#include <algorithm>
#include <cmath>

#include "core/CurvatureAnalysis.h"

namespace dn {

double draftAngle(const ON_3dVector& normal, const ON_3dVector& pull)
{
    return std::asin(std::clamp(normal * pull, -1.0, 1.0)) * 180.0 / ON_PI;
}

void draftColour(double angle, double lo, double hi, float rgb[3])
{
    double t = angle <= lo ? 0 : angle >= hi ? 1 : (hi > lo ? (angle - lo) / (hi - lo) : 1);
    if (angle < lo) t = 0;
    rgb[2] = 0;
    if (t < 0.5) {
        rgb[0] = 1;
        rgb[1] = float(2 * t);
    } else {
        rgb[0] = float(2 * (1 - t));
        rgb[1] = 1;
    }
    // A greener green and a redder red at the ends, still bright.
    if (t >= 1) rgb[0] = 0.1f, rgb[1] = 0.8f, rgb[2] = 0.2f;
    if (t <= 0) rgb[0] = 0.9f, rgb[1] = 0.1f, rgb[2] = 0.1f;
}

std::shared_ptr<const DisplayMesh> draftMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (ON_Brep::Cast(g.get())) {
        const auto c = cachedCurvatureMesh(g);
        return c ? c->mesh : nullptr;
    }
    if (ON_Mesh::Cast(g.get())) return cachedMesh(g);
    return nullptr;
}

}  // namespace dn
