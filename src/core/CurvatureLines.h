// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52C (docs/commands/batch52_structure.md, "52C" item 2): lines that follow the principal curvature directions of a
// surface, the two families of lines along which the surface bends most and least (a quad grid along them has flat-ish
// panels and is what a quad grid shell or a cable net follows). Our own code: the directions from openNURBS's
// ON_EvPrincipalCurvatures, the lines integrated in the surface's (u, v) with a midpoint (second-order) step and kept
// evenly apart by seeding new lines a spacing to the side of the lines found and stopping a line when it comes within
// half a spacing of another of its family (the evenly-spaced-streamline idea).
//
// Umbilics (points where the surface bends the same in every direction: the top of a dome, any point of a sphere or a
// plane) have no principal direction; near them the lines wander. They are found on a sample grid (the two curvatures
// closer than a share of the surface's size allows), lines stop when they reach one, and they are reported with a
// radius so the caller can fill that patch otherwise (StructureLayout switches to triangles there). A surface that is
// umbilic almost everywhere (a sphere, a plane) has no curvature lines at all: its isoparametric lines are given instead
// and said (for a surface of revolution these are its meridians and parallels, which are principal lines).
//
// Lengths in model units.

#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CurvatureLineOptions {
    double spacing = 0;   // between neighbouring lines of a family (0: a twelfth of the surface's size)
    int families = 3;     // 1: along the larger curvature, 2: along the smaller, 3: both
    double umbilicShare = 0.25;  // |k1 - k2| * size under this is umbilic (or flat)
    int maxLines = 600;   // both families together
    // Parameters of the surface that belong to the form (a trimmed face's inside); none: all of it.
    std::function<bool(double u, double v)> inside;
};

struct CurvatureLine {
    ON_Polyline points;
    std::vector<ON_2dPoint> uv;        // the same points in the surface's parameters
    std::vector<ON_3dVector> normals;  // the surface's unit normal at each point
    int family = 0;                    // 0: along the larger curvature (the direction it bends most), 1: the smaller
    bool iso = false;                  // an isoparametric line given instead (an umbilic surface)
};

struct UmbilicPoint {
    ON_3dPoint at;
    ON_2dPoint uv;
    double radius = 0;  // model units: the patch round it where the directions are not to be trusted
    bool flat = false;  // flat there (no curvature at all) rather than bending alike every way
};

struct CurvatureLinesResult {
    std::vector<CurvatureLine> lines;
    std::vector<UmbilicPoint> umbilics;
    bool umbilicSurface = false;  // umbilic (or flat) nearly everywhere: isoparametric lines given instead
    bool flatSurface = false;     // flat nearly everywhere
    double size = 0;              // the surface's size the shares are of
    double spacing = 0;           // used
    std::vector<std::string> notes, notesZh;
};

// The principal curvatures (algebraic: k1 >= k2) and their unit directions at (u, v); false at a degenerate point.
bool principalAt(const ON_Surface& s, double u, double v, double& k1, double& k2, ON_3dVector& d1, ON_3dVector& d2, ON_3dPoint* p = nullptr,
                 ON_3dVector* n = nullptr);

CurvatureLinesResult curvatureLines(const ON_Surface& s, const CurvatureLineOptions& o);
// Every face of the brep (its trims followed: lines stop where they leave the face).
CurvatureLinesResult curvatureLines(const ON_Brep& b, const CurvatureLineOptions& o);

}  // namespace dn
