// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI" item 1): how people say a curved or
// non-orthogonal mass, read into card 59A's operations (MassForm.h parseOps), card 59D's form (MassFlow.h
// parseFlowForm) and card 59C's BuildingFromMass (MassBuilding.h), in English and Chinese:
//   "a tower twisted 30 degrees", "扭转 30 度的塔"           -> twist 30
//   "lean 10 degrees north", "向北倾斜 10 度"                -> lean 10 toward=N
//   "a walkable sloped roof", "能走上去的斜屋面"             -> ramp 1:12 toward=N (walkable)
//   "flowing like Hadid", "像哈迪德那样流动"                 -> form flow (Hadid's), style zaha-hadid
//   "a crumpled metal roof like Gehry", "盖里那样的皱板屋面" -> form crumple (Gehry's), style frank-gehry
//   "pixel-stacked housing", "像素堆叠的住宅"                -> pixel 5 m by=void ..., function residential
//   "make this mass a building", "把这个体块变成楼"          -> BuildingFromMass
// Rules, not a language model: keywords in both languages, the number nearest each one (degrees, metres, a slope
// 1:12, a share), a compass word near it. A choice left open (flowing: one mass or a ribbon; a sloped roof: walkable
// or warped; a twist or a lean with no angle; a lean with no side; two forms at once) is not guessed: `ask` is set,
// with `candidates`, each one way to say it exactly. Lengths written into ops and form are in model units
// (unitsPerMetre a metre); lengths in the words are metres unless "mm" is said. Our own words and rules.
#include <optional>
#include <string>
#include <vector>

namespace dn::arch::mass::say {

struct Reading {
    std::vector<std::string> ops;   // each one op as parseOps reads it (model units)
    std::string form;               // one line as parseFlowForm reads it (model units); empty: none
    bool building = false;          // the words ask for a building on the mass (BuildingFromMass)
    std::string function;           // residential, office, retail (empty: not said)
    std::string style;              // a library style the words name (zaha-hadid, frank-gehry ...), for the building
    bool tower = false;             // "tower", 塔
    std::optional<double> height;   // model units
    std::optional<int> storeys;
    std::optional<double> width, depth;  // a footprint said ("40 x 25 m"), model units
    std::optional<double> pixelCell;     // pixel's cell (model units): its storeys are a cell high (cubes)
    std::vector<std::string> read;  // what was read, one phrase each ("twist 30 degrees", "walkable roof 1:12")
    std::vector<std::string> notes; // what was taken because the words did not say it (a side, a default size)
    std::string ask;                // a question when a choice is left open (empty: none)
    std::vector<std::string> candidates;  // ways to say it exactly: "form=\"flow ...\"", "say=\"... walkable ...\""
    bool empty() const { return ops.empty() && form.empty() && !building; }
};

Reading read(const std::string& text, double unitsPerMetre);

// Card 58H: the words name architecture (a building, a tower, floors, a roof, a function or an architect's style, in
// English or Chinese): an intent with no op= is read as op=mass only then.
bool namesArchitecture(const std::string& text);

// The phrases known, for an answer that read nothing (one line each, English and Chinese).
const std::vector<std::string>& examples();

}  // namespace dn::arch::mass::say
