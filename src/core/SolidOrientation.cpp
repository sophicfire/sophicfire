// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): solids turned outward when a command makes them inward.
#include "core/SolidOrientation.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Meshing.h"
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

namespace {
// ON_Brep keeps its solid mark protected (0 unset, 1 faces out, 2 faces in, 3 not a solid): read, never set, here.
struct SolidMark : ON_Brep {
    static int of(const ON_Brep& b) { return b.*(&SolidMark::m_is_solid); }
};
}  // namespace

bool markedInward(const ON_Brep& b) { return SolidMark::of(b) == 2 && b.IsSolid(); }

namespace {
double roughSignedVolume(const ON_Brep& b)
{
    MeshSettings s;
    s.maxDeviation = std::max(s.maxDeviation, 2e-3 * b.BoundingBox().Diagonal().Length());
    s.maxAngle = 20;
    const DisplayMesh m = meshBrep(b, s);
    if (m.faces.empty()) return std::nan("");
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}
}  // namespace

SolidOrientation orientSolidOutward(ON_Brep& b, bool roughly)
{
    SolidOrientation r;
    if (!b.IsSolid()) return r;
    r.solid = true;
    const double v = roughly ? roughSignedVolume(b) : signedSolidVolume(b);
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
