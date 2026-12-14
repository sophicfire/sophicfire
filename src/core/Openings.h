// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39J2 (docs/commands/batch39_plan.md): how many openings an object has, so a client can count its result (a SubD
// bar with three cup ends: three openings). Two kinds are told apart:
//  - open rims: loops of open edges (a cup made as an open shell, a tube's open end): the surface really has a hole
//    there. Each with its size (across, round it) and where.
//  - recess mouths: on a closed surface, a cavity with one mouth (ExtrudeSubD Inset=W -depth, intent subd op=socket):
//    found by rays: a place of the surface from which every ray leaning 65 degrees off its normal (8 round it) meets the
//    object again lies inside a cavity; such places joined together are one recess, its width and depth measured.
// Holes through (genus: a ring, a tunnel) are counted apart and are not openings (each is a way through, both ends).
// SubD (measured on its smooth surface), meshes and polysurfaces.

#include <memory>
#include <string>
#include <vector>

#include "core/ObjectInfo.h"
#include "opennurbs.h"

namespace dn {

struct OpeningRim {
    ON_3dPoint centre;
    ON_3dVector normal = ON_3dVector::ZeroVector;  // the loop's plane (unit; zero when it has none)
    double across = 0;     // the widest distance between two of its points
    double perimeter = 0;  // its length round
    int edges = 0;
};

struct OpeningRecess {
    ON_3dPoint centre;     // the middle of the cavity's surface
    ON_3dVector axis;      // the way out of it (unit: the mean normal of its surface)
    double width = 0;      // across the cavity, square to the axis (about its inside diameter)
    double depth = 0;      // from the mouth's rim to the floor along the axis (card 39K-bug; was the cavity's surface)
    double area = 0;       // of the surface inside it
};

struct OpeningsReport {
    bool measured = false;
    std::string why;  // when not measured
    std::vector<OpeningRim> rims;
    std::vector<OpeningRecess> recesses;
    int through = -1;  // holes through (genus); -1 when not known
    bool recessesLooked = false;
    int count() const { return int(rims.size() + recesses.size()); }
    std::string text() const;  // "3 openings: 3 recess mouths (about 4.2 across ...)"
};

// The openings of a SubD, mesh, polysurface or extrusion (others: not measured).
OpeningsReport openingsOf(const ON_Geometry& g);
// The same, kept while the geometry is the same (get_object and check ask often).
OpeningsReport openingsOf(const std::shared_ptr<const ON_Geometry>& g);
// {"count", "open_rims", "recesses", "through", "list": [...], "summary"} for get_object and check.
Info openingsInfo(const OpeningsReport& r);

}  // namespace dn
