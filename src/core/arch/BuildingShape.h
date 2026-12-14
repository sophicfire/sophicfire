// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65F (docs/commands/batch65_arch_style_quality.md "65F"): Building Rules' own moves, whatever the style. Before,
// a building was its storeys' plans pushed up with windows in them: no entrance to speak of, the ground and top storeys
// only taller or shorter, one mass one building, one section, and the roof and the walls meeting anyhow. Each move here is
// a rule (Rules::entry, ends, section, edge, group in BuildingRules.h) that a style's data turns on; none is a shape
// for one style:
//   - the entrance: a canopy, a recess cut into the ground storey, a lobby two storeys high behind glass;
//   - the ground and top storeys: set in (with an arcade of columns on the line above), on pilotis; the top storeys
//     stepped back, reaching out, or a crown frame over the roof;
//   - the section: split levels (the back half of the plan half a storey up), an atrium through the upper storeys;
//   - where the roof meets the walls: a coping over the parapet, a flat roof carried out as an eave, a gutter, a flush
//     edge with a thin trim;
//   - several masses as one building: the main one and lower secondary ones, covered walks or bridges between them, a
//     wall round them with a gate.
// Plain C++ and openNURBS, no Qt.

#include <functional>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"

namespace dn::arch::building::shape {

// The words each rule takes (the format's enums use the same lists).
const std::vector<std::string>& entryWords();      // canopy, recess, double
const std::vector<std::string>& groundWords();     // none, pilotis, recess, arcade
const std::vector<std::string>& topWords();        // none, setback, overhang, crown
const std::vector<std::string>& sectionWords();    // none, split, atrium
const std::vector<std::string>& edgeWords();       // auto, coping, eave, gutter, flush
const std::vector<std::string>& groupWords();      // none, lot, all
const std::vector<std::string>& linkWords();       // none, covered, bridge
const std::vector<std::string>& enclosureWords();  // none, wall

// Whether any move is asked for; what is wrong with the words (empty when right).
bool any(const Rules& r);
std::string check(const Rules& r);
// The rules with the moves that are other rules already laid in: a top setback (Setback Above), pilotis (a mass
// operation), the roof edge's parapet and overhang (eave: none and carried out; flush: none; gutter: a low upstand).
Rules prepared(const Rules& r);

// What the moves did to the storeys' plans (Building Rules calls plans() after making its storeys, before the cores).
struct Plans {
    int entrance = -1;          // storey 0's edge the entrance is now on (-1: as Building Rules finds it)
    Pt spanA, spanB;            // the entrance's span on the facade line (model units)
    bool hasSpan = false;
    std::vector<std::pair<Pt, Pt>> glass;  // facade lines glazed whole (a double-height lobby's back wall)
    std::vector<char> voids;    // per storey: the atrium is a hole in its plan
    Ring atrium;                // the atrium's outline (counterclockwise), empty when none
    bool atriumToRoof = false;
    Region groundOuter;         // the ground storey's plan before it was set in (the arcade's line)
    bool arcade = false;
    bool voidAt(int i) const { return i >= 0 && size_t(i) < voids.size() && voids[size_t(i)]; }
    // A facade on a glazed line (a to b on it): its hint; null when none.
    const FacadeHint* hintOn(const Pt& a, const Pt& b, double tol) const;
};
// How Building Rules scores an outer edge of a plan for the entrance (larger is better; -1e300: never).
using EdgeScore = std::function<double(const Region& plan, size_t edge)>;
Plans plans(const Rules& r, std::vector<Storey>& storeys, double m, double eps, const EdgeScore& score, std::vector<std::string>& warnings);

// What the parts need of the building as made.
struct Context {
    double m = 1, slab = 0.3, wall = 0.3, parapet = 0, ztop = 0, bay = 3.6;
    bool flat = true;
    Region roofPlan;
    int entranceEdge = -1;      // on storey 0's plan
    double eaveZ = 0, overhang = 0, fascia = 0;  // pitched roofs
    std::vector<int> gables;    // the roof's gable edges (of roofPlan's outer ring)
    // Card 74G: how big the building is against a small block (its longest plan side over 40 m, its height over 20 m,
    // the larger; 1 to 2.5): the canopy, the coping, the gutter and the crown's members grow with it, so they still
    // read on a large mass instead of thinning to a line.
    double scale = 1;
    int storeys = 0;
};
// The parts the moves add: the entrance canopy, the arcade's columns, the crown, the atrium's glass roof, the roof
// edge's coping, gutter or trim.
void addParts(Building& B, const Rules& r, const Plans& p, const Context& c);

// Split levels: the plan cut across its long side, the back half built half a storey up; one building.
bool wantsSplit(const Rules& r);
Building buildSplit(const Input& in, const Rules& r, double tol);

// Several masses as one building. `roles`: per mass "main", "gate" or "" (the largest is the main one when none says).
Building buildGroup(const std::vector<Input>& masses, const std::vector<std::string>& roles, const Rules& r, double tol);

}  // namespace dn::arch::building::shape
