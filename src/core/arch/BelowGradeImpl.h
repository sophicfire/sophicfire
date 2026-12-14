// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C8: what BelowGrade.cpp and BelowGradeCover.cpp share (BelowGrade.h says what they make).

#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl::below {

inline ON_3dVector v3(const ON_2dVector& v) { return ON_3dVector(v.x, v.y, 0); }
inline ON_2dVector perp(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }  // a quarter turn left
inline double lenOf(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
inline ON_2dVector unit(const ON_2dVector& v) { return lenOf(v) > 0 ? v / lenOf(v) : ON_2dVector(0, -1); }

// A rectangle round c: half sides ht along t, hn along n (counterclockwise when n is t turned left).
Ring rectAt(const Pt& c, const ON_2dVector& t, const ON_2dVector& n, double ht, double hn);
// A profile (x along `along` from `origin`, y up from z) pushed `width` to the left of `along`: a closed prism.
ON_Brep* uprightPrism(const Pt& origin, double z, const ON_2dVector& along, const Ring& prof, double width);
// b added to `into` (made when null); b deleted.
void append(ON_Brep*& into, ON_Brep* b);
// A closed brep: every edge between two faces.
bool closedBrep(const ON_Brep& b);

// A stair hole, read back from its site mark (kind stair_hole): its centre, the way the stair goes down (d) and across
// it (s, to the left of d), half its length along d and half its width, the level it goes down to (model units, below
// the ground: depth > 0) and the ground's height.
struct Hole {
    Pt c;
    ON_2dVector d{0, 1}, s{-1, 0};
    double hl = 0, hw = 0, depth = 0, z0 = 0;
    Pt entry() const { return c - d * hl; }
    Ring ring(double grow = 0) const { return rectAt(c, d, s, hl + grow, hw + grow); }
};
std::vector<Hole> holesOf(const Work& w);
// The ground's height (the mass's foot) and the ground slab's thickness (model units).
double groundZ(const Work& w);
double groundThickness(const Work& w);
// Pieces of these kinds taken off (a hole's parapet when a cover takes its place); how many.
int takeKinds(Work& w, const std::vector<std::string>& kinds, const std::function<bool(const ON_BoundingBox&)>& where = {});

}  // namespace dn::arch::moves::impl::below

namespace dn::arch::moves::impl {
void addCoverMove(std::vector<dn::form::MoveKind>& v);  // entrance_cover (BelowGradeCover.cpp)
void registerBelowMeasures();
// below_grade with its defaults (a stair hole in the building's place, a hall under it): entrance_cover asked with no hole.
Did defaultHole(const dn::form::MoveContext& c, Work& w, std::vector<std::string>& notes);
}  // namespace dn::arch::moves::impl
