// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C5 (docs/commands/batch74_design_moves_library.md "74C5"): light from above the roof line. The solids of a roof
// lantern (a box rising out of the roof, glazed all round, on one or two sides, or louvred as a vent, its top flat or a
// shed), of a raised crown (a strip of the roof along the ridge, or the top of a hip, lifted off the rest on a slot of
// glass or louvres) and of a clerestory band (glass standing on a line: where a roof steps, where an eave is lifted off
// the walls, round a crown), and the light well each lantern cuts through the roof under it. Plain geometry: the style
// moves roof_lantern and clerestory (StyleMovesLight.cpp) place them on a building; 74C6's roof planes can call band()
// on the edge where two planes step. Lengths in model units (`m` a metre). Plain C++ and openNURBS, no Qt.

#include <memory>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"

namespace dn::arch::rooflight {

using Pt = building::Pt;
using Ring = building::Ring;

// The solids made, by what they are (the caller makes them pieces: walls, glass, frames, roofs).
struct Made {
    std::vector<std::unique_ptr<ON_Brep>> walls;    // the lantern's upstand, posts and head; a band's end walls
    std::vector<std::unique_ptr<ON_Brep>> glass;    // panes
    std::vector<std::unique_ptr<ON_Brep>> frames;   // mullions, louvre blades
    std::vector<std::unique_ptr<ON_Brep>> roofs;    // a lantern's cap, a raised crown (one each)
    std::vector<std::unique_ptr<ON_Brep>> panels;   // a shed cap's solar panels
    double glassArea = 0;                           // one side of the panes (model units squared)
    double bandLength = 0;                          // clerestory bands' length along their lines
};

// The roof's top: the highest point of these solids over a plan point (a vertical line cast down on their meshes).
class Surface {
public:
    Surface(const std::vector<const ON_Brep*>& roofs, double tol);
    bool empty() const { return tris_.empty(); }
    // The top over (x, y); false when no roof is over it.
    bool topAt(double x, double y, double& z) const;
    // The top over a point, the nearest found along the segment toward `toward` when nothing is over it (a plan point
    // just off the roof's edge); `fallback` when none.
    double topNear(const Pt& p, const Pt& toward, double fallback) const;
    double maxZ() const { return zmax_; }
    double minZ() const { return zmin_; }

private:
    struct Tri {
        ON_3dPoint a, b, c;
        double x0, y0, x1, y1;
    };
    std::vector<Tri> tris_;
    double zmax_ = 0, zmin_ = 0;
};

// A plan rectangle: centre, long axis (unit), half sides along it and across it. Its corners counterclockwise.
struct Rect {
    Pt c;
    ON_2dVector u{1, 0};
    double hu = 1, hv = 1;
    Ring ring() const;
    ON_2dVector v() const { return ON_2dVector(-u.y, u.x); }
};

// A box lantern on the roof.
struct Lantern {
    Rect at;                         // its footprint (the light well under it)
    double top = 0;                  // z of its top (flat), or of the high side of a shed top
    std::string glazing = "all";     // all, one_side, two_sides (the two long sides), vent (louvres all round), none
    ON_2dVector toward{0, 1};        // one_side: the side looking most this way is glazed (and the shed rises to it)
    std::string face = "glass";      // what the glazed sides are: glass or louvre; pv: glass, solar panels on a shed top
    std::string cap = "flat";        // flat, shed (falling away from the glazed side)
    double slope = 12;               // shed: degrees
    double m = 1;
    double wall = 0.2, upstand = 0.35, head = 0.3, capThick = 0.22, capOver = 0.3, mullions = 1.5;
};
// The lantern's solids standing on the roof surface (its walls start at the roof under each point of the footprint's
// edge). False with why when it would not stand (no roof under it, too low).
bool boxLantern(const Surface& roof, const Lantern& l, Made& out, std::string& why);

// Cut a plan outline out of a closed solid from z0 to z1 (a light well through a roof or a floor). Null when the solid
// does not reach into it (left as it is); `why` says when a cut failed.
std::unique_ptr<ON_Brep> cutWell(const ON_Brep& b, const Ring& outline, double z0, double z1, double tol, std::string& why);

// A raised crown: the roof's top skin over the footprint (`thick` deep, measured upright) lifted `rise + thick`, the
// slot between it and the roof glazed (glazing all), louvred (vent) or left open (open); `roof` is the roof solid,
// returned with the footprint cut out (the light well) in `cutRoof`.
struct Crown {
    Rect at;
    double rise = 0.4;               // the slot's height
    double thick = 0.25;             // the crown's depth (the roof's top skin)
    std::string glazing = "all";     // all (glass), vent (louvres), open
    double m = 1;
};
bool raisedCrown(const ON_Brep& roof, const Surface& surface, const Crown& c, double tol, Made& out, std::unique_ptr<ON_Brep>& cutRoof, std::string& why);

// A clerestory band: glass on the line a-b from z0 to z1 (z1 may vary: `topA` and `topB` at the ends, linear), its
// pane `inset` in from the line toward the left of a->b (the inside of a counterclockwise plan) and `thick` thick;
// mullions every `mullions`; `share` of the line glazed (centred), the ends walls `wall` thick. Louvres instead of
// glass when `louvre`.
struct Band {
    Pt a, b;
    double z0 = 0, topA = 0, topB = 0;
    double share = 1;
    double inset = 0.1, thick = 0.04, wall = 0.25, mullions = 1.5;
    bool louvre = false;
    double m = 1;
};
void band(const Band& s, Made& out);

// The measures on a building's pieces (core/arch/ArchFit.h): lantern_count, lantern_share, clerestory_length (done once).
void registerMeasures();

}  // namespace dn::arch::rooflight
