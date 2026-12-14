// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C7: the kinds of column (docs/commands/batch74_design_moves_library.md "74C7"): straight (a plain round shaft,
// what every column was before), flared (the shaft opening into a round or square head that meets the slab: a mushroom
// with a short flare, a trumpet with a long one), umbrella (a shaft carrying its own canopy, an upturned cone or pyramid
// whose rim is the roof), branching (the shaft splitting into 3-6 arms that reach up to the slab) and arched (ribs
// between neighbouring columns, their undersides arches, so a row of columns shows a row of arches along the eave).
// Each column is made of closed solids: its shaft (so it still counts as a column) and its head apart, touching it.
// The style move column_forest (StyleMovesColumns.cpp) repeats one on a grid under a roof.

#include <string>

#include "opennurbs.h"

namespace dn::arch::columns {

enum class Kind { Straight, Flared, Umbrella, Branching, Arched };
// straight, flared (mushroom, trumpet, 蘑菇, 喇叭), umbrella (伞), branching (tree, 分叉, 树), arched (four_arches, 拱);
// false when none.
bool readKind(const std::string& word, Kind& out);
const char* kindName(Kind k);
// "straight, flared, umbrella, branching or arched"
const char* kindWords();

// One column's shape (model units).
struct Spec {
    Kind kind = Kind::Straight;
    double shaft = 0.5;   // the shaft's diameter
    bool square = false;  // the head square in plan (else round)
    double spanU = 0, spanV = 0;  // the head's width across along the grid's u and v (a round head takes the smaller)
    double depth = 0;     // flared: the flare's height (plate included); umbrella: neck to rim; branching: split to top;
                          // arched: the arches' rise (springing to crown)
    double plate = 0.2;   // flared: the head's plate; umbrella: the shell's thickness; arched: the ribs' depth at the crown
    int branches = 4;     // branching: 3-6 arms
    double arm = 0;       // branching: an arm's diameter (0: 0.6 of the shaft)
    double rib = 0;       // arched: a rib's width (0: the shaft's)
    bool pointed = true;  // arched: pointed arches (else round)
};

// Where the shaft stops and the head starts, for a column from z0 to z1.
double shaftTop(const Spec& s, double z0, double z1);

// One column standing at p from z0 (its foot) to z1 (the underside it carries; an umbrella's rim): its shaft into
// `shafts`, its head (capital, arms, canopy) into `heads`, closed solids each (an arched column's head is its ribs:
// rib()). `u` the grid's direction (a square head and the arms turn with it). False with why.
bool column(const Spec& s, const ON_2dPoint& p, double z0, double z1, const ON_2dVector& u, ON_Brep& shafts, ON_Brep& heads, std::string& why);

// Arched: a rib from the column at a to the one at c, under z1: full height over each column's head (from the springing
// z1 - depth), its underside an arch up to a crown `plate` under z1; `width` across (the spec's rib).
void rib(const Spec& s, const ON_2dPoint& a, const ON_2dPoint& c, double z1, ON_Brep& ribs);

// A closed brep's every edge between two faces (closed solids, several may be in one brep).
bool closedSolids(const ON_Brep& b);

}  // namespace dn::arch::columns
