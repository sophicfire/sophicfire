// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card BASE-B (docs/commands/base_surface.md): the quality of a base surface (a SubD cage, or a mesh taken as one) as
// numbers, for MCP's `check checks=["base_surface"]`. An AI client cannot judge reflections from a screenshot, so what a
// designer reads off the zebra and the wireframe is measured here: openings cut into the base, feature lines running end
// to end, even loop spacing on the panels, poles at corners not in the middle of panels, a lean vertex budget, the
// curvature along the structure lines (its sign changes: the bumps and wiggles a reflection would show), symmetry, and
// the proportions against a reference.
//
// No Qt.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/BaseDensity.h"
#include "core/MirrorPlane.h"

namespace dn {

struct BaseSurfaceLimits {
    std::vector<std::vector<unsigned>> loops;  // feature loops given as SubD edge ids (empty: the creased chains are found)
    std::optional<int> openingsAllowed;        // how many openings the base may have (left out: no small ones, at most 4)
    std::optional<int> budget;                 // the most control faces (left out: 500 a half model, 1000 a whole one)
    std::optional<int> maxWobbles;             // sign changes of the curvature along one structure line (default 2)
    int mirrorAxis = -2;                       // -2: found; -1: none; 0 x, 1 y, 2 z (the plane through 0)
    BaseDensityLimits density;                 // card CAGE4: the density row's thresholds (core/BaseDensity.h)
};

// One structure line: a chain of edges running through regular points (or along creases), measured on the limit surface.
struct BaseLine {
    std::vector<unsigned> edges;  // SubD edge ids in order
    bool creased = false;         // along creased edges (a feature line)
    bool closed = false;
    std::string startEnd, endEnd;  // what it ends at: "border", "mirror", "pole", "junction", "dangling" ("" closed)
    double length = 0;            // on the limit surface
    int bumps = 0;                // sign changes of the curvature across the surface (normal curvature): dents and bulges
    int wiggles = 0;              // sign changes of the sideways curvature (along the surface): an S where it should run clean
    double roughness = 0;         // how unevenly the curvature changes (0 perfectly even)
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
};

struct BaseOpening {
    int edges = 0;
    bool closed = true;       // a loop (false: runs to the mirror plane)
    double size = 0;          // its box diagonal
    ON_3dPoint centre;
    bool small = false;       // under 5 % of the model's diagonal: a window, lamp or vent, which belongs in the detail layer
};

struct BasePole {
    unsigned vertex = 0;
    int valence = 0;
    ON_3dPoint at;
    bool corner = false;      // at a crease, a border, an opening or a tight bend (fine); false: in the middle of a panel
};

struct BasePanel {
    int faces = 0;
    double areaCv = 0;        // the faces' areas: standard deviation over mean
    double neighbourP95 = 1;  // across its edges, the larger face's area over the smaller's: the 95th percentile
    double neighbourMax = 1;
    ON_3dPoint centre;
};

struct BaseSurfaceReport {
    bool ok = false;
    std::string why;          // when not measured
    int vertices = 0, faces = 0, edges = 0;
    double diagonal = 0;
    // mirror
    int mirrorAxis = -1;      // 0 x, 1 y, 2 z, 3 a turned plane (card CAGE2), -1 none
    MirrorPlane plane;        // card CAGE2: the plane itself (through the object's middle when it is off the world's)
    bool half = false;        // a half model (all on one side of the plane, its open edges on it)
    double mirrorError = 0;   // half: the largest distance of its mirror-plane points from the plane; whole: of a point from its mirror image
    // the checks
    std::vector<BaseOpening> openings;
    std::vector<BaseLine> features;  // creased chains, or the loops given
    std::vector<BaseLine> lines;     // every structure line (edge loops through regular points), the measured ones
    int linesThrough = 0;            // of them, how many run end to end (closed, or border / mirror / crease to border / mirror / crease)
    std::vector<BasePole> poles;
    std::vector<BasePanel> panels;
};

BaseSurfaceReport analyzeBaseSurface(const ON_SubD& s, const BaseSurfaceLimits& lim);

}  // namespace dn
