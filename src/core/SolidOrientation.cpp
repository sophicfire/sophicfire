// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): solids turned outward when a command makes them inward.
#include "core/SolidOrientation.h"

#include <cmath>
#include <cstdio>

#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string volumeText(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%+.6g", v);
    return buf;
}

}  // namespace

double signedSolidVolume(const ON_Brep& b) { return meshVolume(b); }

SolidOrientation orientSolidOutward(ON_Brep& b)
{
    SolidOrientation r;
    if (!b.IsSolid()) return r;
    r.solid = true;
    const double v = signedSolidVolume(b);
    if (std::isnan(v)) return r;
    if (v < 0) {
        b.Flip();
        r.flipped = true;
    }
    b.SetSolidOrientationForExperts(1);
    r.volume = std::fabs(v);
    return r;
}

std::string orientationNote(const std::vector<SolidOrientation>& made)
{
    int solids = 0, flipped = 0;
    double flippedVolume = 0, volume = 0;
    for (const SolidOrientation& s : made) {
        if (!s.solid) continue;
        ++solids;
        volume = s.volume;
        if (s.flipped) ++flipped, flippedVolume = s.volume;
    }
    if (!solids) return {};
    std::string s = solids == 1 ? " Volume " + volumeText(volume) + " (normals out)."
                                : " " + std::to_string(solids) + " solids, volumes positive (normals out).";
    if (flipped == 1)
        s += std::string(solids == 1 ? " It" : " 1 of them") + " came out inside out (volume " + volumeText(-flippedVolume) + ", normals in): turned outward.";
    else if (flipped > 1)
        s += " " + std::to_string(flipped) + " came out inside out (negative volume, normals in): turned outward.";
    return s;
}

}  // namespace dn
