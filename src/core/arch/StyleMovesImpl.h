// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65B: what the style moves' files share (StyleMoves.cpp, StyleMovesWalls.cpp, StyleMovesRoof.cpp): the state a
// run carries (the rules, then the building), reading the move's place (facades, storeys) and making pieces.

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "core/FormMoves.h"
#include "core/UrbanPlan.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/StyleMoves.h"

namespace dn::arch::moves::impl {

namespace bld = dn::arch::building;
using Pt = bld::Pt;
using Ring = bld::Ring;
using Region = bld::Region;

// The run's state: the rules (the mass moves add to them), then the building made with them (its pieces shared, a
// move copying only what it changes).
struct Work : dn::form::Carried {
    bld::Rules rules;
    std::vector<Json> later;  // building steps the mass moves ask for (atrium's glass roof, cloister's gallery, arcade's front)
    const bld::Input* in = nullptr;
    std::shared_ptr<const bld::Building> base;  // storeys, height (its pieces are in `pieces`)
    std::vector<std::shared_ptr<const bld::Piece>> pieces;
    double m = 1, tol = 0.001;
    int storeysGuess = 1;  // before the building: storeys the mass will have
    // Card 74C4: the site elements made so far, so a later one can stand by them (a path ends at a ring's opening, a name
    // wall stands beyond a pool): kind (pool, ring, path ...), centre, the way it looks out (a ring's opening, a pool's
    // far side), its size (radius; half sides along and across n) and its floor's height (model units).
    struct SiteMark {
        std::string kind;
        Pt c;
        ON_2dVector n{0, -1};
        double r = 0, hu = 0, hv = 0, z = 0;
    };
    std::vector<SiteMark> site;
    // Card 74C8: what is cut into the ground (stair holes, sunken courts, a sunken ring, a pool's basin, a path, a moat):
    // plan rings the ground plane leaves open; whether a ground plane is made (it is remade as more is cut), its margin
    // past what stands on it and its plot (metres, -1: the defaults); how far the building was set down (model units).
    std::vector<Ring> groundHoles;
    bool groundMade = false;
    double groundMargin = -1, groundPlot = -1, groundThick = -1;
    double sunk = 0;
};

const Work* workOf(const dn::form::MoveContext& c);
// A copy to change (the pieces still shared).
std::shared_ptr<Work> edit(const dn::form::MoveContext& c);

// The move's numbers: metres to model units, shares and counts as they are, clamped.
double metres(const Json& mv, const char* key, double fallback, double lo, double hi, double m);
double value(const Json& mv, const char* key, double fallback, double lo, double hi);
// Counts from a ratio of two lengths (a facade over a spacing): a ratio that is a whole number (or a half, rounded)
// counts the same in any unit. 13.2 / 2.2 is 5.9999999999999991 in metres but 13200 / 2200 is exactly 6 in millimetres,
// so the ratio is nudged by a billionth before it is floored, rounded or ceiled.
inline int floorCount(double ratio) { return int(std::floor(ratio + 1e-9)); }
inline int roundCount(double ratio) { return int(std::lround(ratio + 1e-9)); }
inline int ceilCount(double ratio) { return int(std::ceil(ratio - 1e-9)); }
std::string word(const Json& mv, const char* key, const std::string& fallback);

// A facade: a straight run of a storey plan's ring (a curved ring's nearly straight edges make one run, its chord),
// outward normal n, its bearing, which ring (0 the outer, k the k-th hole: a court) and whether its ends turn convex.
struct Facade {
    Pt a, b;
    ON_2dVector x, n;
    double length = 0, bearing = 0;
    int ring = 0, index = 0;
    bool convexStart = true, convexEnd = true;
    ON_3dPoint at(double s, double z, double d = 0) const { return ON_3dPoint(a.x + x.x * s + n.x * d, a.y + x.y * s + n.y * d, z); }
};
std::vector<Facade> facadesOf(const Region& plan, double m);
// Does the facade belong to `on` (all, N S E W NE ..., long, short, front, back, ends, court, street)?
bool facadeOn(const Facade& f, const std::string& on, const Region& plan, const ON_2dVector& facing);
std::vector<Facade> facadesOn(const Region& plan, const std::string& on, const ON_2dVector& facing, double m);
// The storeys `levels` names (all, ground, top, upper, lower, middle, "2-4", "3"; storeys from 1).
std::vector<int> levelsOf(const std::string& levels, int n);
// The plan's box: centre, long axis, half sides.
dn::urban::Obb boxOf(const Region& plan);

// ---- pieces
std::shared_ptr<bld::Piece> piece(bld::Part part, int storey, const std::string& kind, ON_Brep* brep, const std::string& fn = {});
void add(Work& w, bld::Part part, int storey, const std::string& kind, ON_Brep* brep);
// The storey's function (the building's ground or upper).
std::string functionOf(const Work& w, int storey);
// Faces of the storey's walls, glass, frames and balconies standing on these facades (within `band` of the facade's
// line) taken off; pieces left with no face dropped. The number of faces taken. Card 74C2: `take`, when given, says which
// of them go (by each one's box, and whether it is part of a wall).
int strip(Work& w, int storey, const std::vector<Facade>& fs, double band, bool walls = true, const std::function<bool(const ON_BoundingBox&, bool wall)>& take = {});
// Roof pieces (part Roof) of these kinds taken off (all kinds when empty); how many.
int stripRoof(Work& w, const std::set<std::string>& kinds);
double topOf(const Work& w);   // the roof's top (model units)
double footOf(const Work& w);  // the ground storey's foot

// An opening in a wall, in facade coordinates (s along it from a, z up from the storey's foot), counterclockwise.
struct Opening {
    Ring poly;
    double reveal = -1;  // the glass this far in from the outer face (-1: the move's)
    bool glass = true;
};
Ring rectRing(double s0, double s1, double z0, double z1);
Ring roundRing(double cs, double cz, double r, int k = 20);
Ring archRing(double s0, double s1, double z0, double springing, int k = 10);
// A wall on facade f from z0 up h, thickness t inward, its ends trimmed at convex corners (so walls meet once), with
// the openings cut through it and glass set `reveal` in. Pieces added on the storey (part Wall kind, glass Glass).
void wallWithOpenings(Work& w, int storey, const Facade& f, double z0, double h, double t, const std::vector<Opening>& ops, double reveal,
                      const std::string& kind);
// The glass openings on facade f at storey i (from the glass pieces there), as s/z boxes [s0, s1, z0, z1] (z from z0).
std::vector<std::array<double, 4>> glassOn(const Work& w, int storey, const Facade& f, double z0, double h);
// The intervals of [0, L] left after taking off the given [s0, s1] (sorted, merged).
std::vector<std::pair<double, double>> without(double L, std::vector<std::pair<double, double>> cut);

// A box standing on the facade: from s0 to s1 along it, z0 to z1, from d0 to d1 out of it (d < 0: inward).
void boxOn(ON_Brep& b, const Facade& f, double s0, double s1, double z0, double z1, double d0, double d1);
// A thin closed plate standing square out of the facade: level at z from s0 to s1 (`level`), or upright at s from
// z0 to z1; `out` how far it stands out. Lines on a wall (courses, joints) are drawn so.
void ledgeOn(ON_Brep& b, const Facade& f, double s0, double s1, double z, double out);
void finOn(ON_Brep& b, const Facade& f, double s, double z0, double z1, double out);
// A small square on the facade, `d` out of it (a tie hole's mark).
void dotOn(ON_Brep& b, const Facade& f, double cs, double cz, double size, double d);
// A level slab from a region at z, h thick.
ON_Brep* slab(const Region& g, double z, double h);
// A prism of a plan ring from z up h.
ON_Brep* prismUp(const Ring& r, double z, double h);

std::string num(double v);
std::string metresText(double v, double m);  // "2.5 m"

// The kinds each file adds (StyleMoves.cpp asks them).
void addWallMoves(std::vector<dn::form::MoveKind>& v);
void addRoofMoves(std::vector<dn::form::MoveKind>& v);
void addSiteMoves(std::vector<dn::form::MoveKind>& v);  // card 74C4 (StyleMovesSite.cpp)
void addColumnMoves(std::vector<dn::form::MoveKind>& v);  // card 74C7 (StyleMovesColumns.cpp)
void addLightMoves(std::vector<dn::form::MoveKind>& v);  // card 74C5: roof_lantern, clerestory (StyleMovesLight.cpp)
void registerLightMeasures();                             // card 74C5: lantern_count, lantern_share, clerestory_length
// Card 74C6: roof_plane and wavy_roof (StyleMovesRoofShape.cpp).
void addRoofShapeMoves(std::vector<dn::form::MoveKind>& v);
// Card 74C8 (BelowGrade.cpp, BelowGradeCover.cpp): ground_plane, below_grade, entrance_cover; the ground plane round the
// building remade over what is cut into it (`need`: make one even when there is none yet).
void addBelowMoves(std::vector<dn::form::MoveKind>& v);
void refreshGround(Work& w, bool need, double plot = -1);  // plot: the element's plot (metres), the ground reaching no further
// Card 74C9: bridge, a footbridge as the building (Bridge.cpp); registers its measures too.
void addBridgeMoves(std::vector<dn::form::MoveKind>& v);
// What a move's body did: a summary when done; else why nothing was done here (skip) or what is missing (gap).
struct Did {
    std::string summary, skip, gap;
};
using Body = std::function<Did(const dn::form::MoveContext&, Work& w, std::vector<std::string>& notes)>;
// A move kind from a body run on a copy of the state: on the building (none yet is a gap), or on the rules (mass).
dn::form::MoveKind buildingMove(const char* op, const char* what, const char* zh, Body body);
dn::form::MoveKind massMove(const char* op, const char* what, const char* zh, Body body);

}  // namespace dn::arch::moves::impl
