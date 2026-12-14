// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sweep1: profiles carried along one rail. See docs/commands/sweep1.md. Written from the general method:
// frames along the rail, profiles placed in those frames, a surface fitted through enough of them.

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class SweepFrame {
    Freeform,  // turns with the rail as little as possible (no needless twist)
    Roadlike,  // keeps "up" along `up` (the construction plane's z)
    // Batch 19 (docs/commands/sweep1.md 第 11 节): "up" follows a surface's normal at the rail (SweepExtras::surfaceNormal).
    AlignWithSurface,
};

// Batch 19 (docs/commands/sweep1.md 第 11 节): more of Sweep1's options.
struct SweepExtras {
    // AlignWithSurface: the surface's normal nearest a point of the rail.
    std::function<ON_3dVector(const ON_3dPoint&)> surfaceNormal;
    // Local shape blending: each profile keeps its shape longer and they change over in the middle (eased); Global
    // (false) changes evenly along the rail.
    bool localBlend = false;
    // Points the sweep starts / ends at (UnsetPoint: none), each placed where it is nearest the rail.
    ON_3dPoint startPoint = ON_3dPoint::UnsetPoint;
    ON_3dPoint endPoint = ON_3dPoint::UnsetPoint;
};

struct SweepResult {
    std::unique_ptr<ON_Brep> brep;  // a surface, or a polysurface where the rail has corners (mitred)
    std::string error;
};
// Profiles keep where they sit relative to the rail (at their nearest rail point) and change from one
// to the next along it. `closed` (rail closed only) joins the end back to the start. The surface is
// within `fit` of the ideal sweep (straight rails: exact).
SweepResult sweep1(const ON_Curve& rail, const std::vector<const ON_Curve*>& profiles, SweepFrame frame, bool closed,
                   const ON_3dVector& up, double tol, double fit = 0.01, const SweepExtras* extras = nullptr);

// Pipe (docs/commands/pipe.md): circles of the given radii swept along the rail, each placed at the rail
// point nearest its point, in the sweep's own frame there so they line up (no twist). The radius changes
// evenly (by length along the rail) between them. `closed` (rail closed only) makes a ring.
SweepResult sweepCircles(const ON_Curve& rail, const std::vector<std::pair<ON_3dPoint, double>>& radii, bool closed,
                         double tol, double fit = 0.01);

// Sweep2 (docs/commands/sweep2.md): profiles carried along two rails, each profile's ends kept on the
// rails. At every place along the way the section is the profile moved, turned and scaled so its ends sit
// on the two rails (`maintainHeight`: stretched only across, its height kept). Several profiles change
// from one to the next. Rails are turned to agree (closed ones get their seams lined up); profiles touch
// both rails within 10 x tol (else `badProfiles` lists them). `closed` (both rails closed) goes all the way
// round. The surface is within `fit` of the ideal sweep; `deviation` reports how far the rails and
// profiles are from it.
struct Sweep2Result {
    std::unique_ptr<ON_Brep> brep;
    std::string error;
    std::vector<size_t> badProfiles;
    double deviation = 0;
};
Sweep2Result sweep2(const ON_Curve& rail1, const ON_Curve& rail2, const std::vector<const ON_Curve*>& profiles,
                    bool maintainHeight, bool closed, double tol, double fit);

// A surface through sections given along a parameter s in [s0, s1] (`section(s)`: NURBS curves all alike
// in structure), with knots across at `knots` (those inside the stretch) and more where it misses the
// sections by over `fit` / 2. The surface's u runs with the sections, v with s; the first and last
// sections are exact. Null if it cannot be fitted.
std::unique_ptr<ON_Brep> fitSectionsAlong(const std::function<ON_NurbsCurve(double)>& section, double s0, double s1,
                                          const std::vector<double>& knots, double fit);

}  // namespace dn
