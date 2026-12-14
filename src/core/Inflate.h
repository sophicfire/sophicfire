// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Inflate (batch 18, docs/commands/balloon.md): a closed planar outline (a curve, or a planar trimmed face with its holes)
// blown up like a pillow. DNURBS's own design (the user's DONG BALLOON LAB has no inflation):
//
// - The region inside the outline is cut into triangles (the outline sampled evenly, a triangular lattice of points
//   inside, Delaunay, the outline's edges kept). That is the top sheet; the bottom sheet is the same sheet, the two sewn
//   together along the outline (the seam, which stays where it is).
// - Pressure pushes each point of the sheet out along its normal by the pressure times its share of the area (a force
//   on the enclosed volume); every edge is a spring that resists stretching (its stiffness 1 / Stretch: Stretch is about
//   how far the cloth stretches at Pressure 1) and resists squashing only weakly (cloth wrinkles rather than pushes).
//   The points move by damped steps (momentum, so it settles in a few hundred steps) until they stop moving (Live) or
//   for the number of steps given. A step that would fold the sheet over itself (a triangle turned over, seen along the
//   plane's normal) or take a point through the plane is held back, so the result never crosses itself.
// - The two sheets are physically the same shape mirrored in the plane, so only the top one is worked out.
// - The result is a SubD: pairs of triangles made into four-sided faces where they make good ones, the seam's edges
//   creases. Thickness > 0 gives a skin of that thickness (the surface offset inwards, a closed solid).

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct InflateOptions {
    double pressure = 1;
    double stretch = 0.1;   // how much the cloth gives (about the stretch at Pressure 1)
    int iterations = 0;     // 0: Live (until it settles)
    double thickness = 0;   // 0: one closed surface
    double spacing = 0;     // the points' spacing on the sheet (0: from the outline's size, about 300 points)
};

// Inflate's options as last used (the command and the Balloon panel share them).
InflateOptions& rememberedInflateOptions();

class InflateSim {
public:
    // Loops in the plane (the first the outline, the others holes; any way round). False with `why` when the region
    // cannot be meshed.
    bool setup(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_Plane& plane, const InflateOptions& o, std::string* why);
    // `n` more steps (fewer when it settles first); gives how many were taken.
    int step(int n);
    // Run to rest (Live) or to `iterations` steps.
    void run();
    bool settled() const { return m_settled; }
    int steps() const { return m_steps; }
    double height() const;  // the highest point above the plane
    // The two sheets as one closed triangle mesh (in world coordinates), the seam's points shared.
    ON_Mesh mesh() const;
    // The SubD (seam creased); null with `why` when openNURBS does not take it.
    std::unique_ptr<ON_SubD> subd(std::string* why = nullptr) const;
    // For the tests: points (in the plane's frame: z up), triangles of the top sheet, which points are on the seam.
    const std::vector<ON_3dPoint>& points() const { return m_x; }
    const std::vector<std::array<int, 3>>& triangles() const { return m_tri; }
    const std::vector<char>& seam() const { return m_fixed; }
    // Whether the top sheet folds over itself anywhere (a triangle turned over seen from above, or a point below the
    // plane): never after setup, kept so by step().
    bool folded() const;
    const InflateOptions& options() const { return m_o; }

private:
    void forces(std::vector<ON_3dVector>& f) const;
    bool flips(int v, const ON_3dPoint& to) const;
    ON_Plane m_plane;
    InflateOptions m_o;
    std::vector<ON_3dPoint> m_x, m_rest;
    std::vector<ON_3dVector> m_v;
    std::vector<char> m_fixed;
    std::vector<std::array<int, 3>> m_tri;
    std::vector<std::pair<int, int>> m_edges;
    std::vector<double> m_len0;
    std::vector<std::vector<int>> m_vertTris;
    double m_pressure = 0, m_dt = 0, m_scale = 1;
    int m_steps = 0;
    bool m_settled = false;
};

// The loops of a closed planar curve or a planar face (outer first), with the plane; false with `why` otherwise.
bool inflateOutline(const ON_Geometry& g, int face, std::vector<std::vector<ON_3dPoint>>& loops, ON_Plane& plane, double tol,
                    std::string* why);

// The whole of it: setup, run, the SubD (with Thickness, the skin).
struct InflateMade {
    std::unique_ptr<ON_SubD> subd;
    std::string error;
    int steps = 0;
    bool settled = false;
    double height = 0;
    int controlPoints = 0, creases = 0;
};
InflateMade inflate(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_Plane& plane, const InflateOptions& o);
// Thickness on a made SubD (offset inwards, joined into a closed skin); null with `why`.
std::unique_ptr<ON_SubD> inflateSkin(const ON_SubD& s, double thickness, std::string* why);

}  // namespace dn
