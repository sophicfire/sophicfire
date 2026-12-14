// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65B (docs/commands/batch65_arch_style_quality.md, "65B"): an architectural style's signature moves. A style's
// `moves` layer is a list of operations ({"op": "light_slits", "name": ..., "on": "S N", "levels": "upper", ...}), in the
// same shape as a form language's operation sequence (card 61A), run by the same executor (core/FormMoves.h): each move
// is a MoveKind registered on its table, each step runs in a scratch document of its own under the step and run time
// limits, and a move that cannot be made goes into _gaps with what is missing (never skipped silently).
//
// About forty generic moves, none tied to a work (the architects and works the styles name are references only):
//   - mass and plan (before the building is made: they become Building Rules' massing ops): stacked_cantilevers,
//     cut_corner, pierced_void, pilotis, terraces, twist (59A's), composition, fan_plan, courtyard, atrium, cloister,
//     arcade;
//   - on the building Building Rules made (its pieces keep their parts, storeys and kinds, so names and levels stay):
//     walls (wall_plates, light_slits, deep_openings, big_holes, undulating_wall, long_window, scattered_openings,
//     gable_walls), skins (stick_lattice, louvres, perforated_panels, double_skin, brick_bond, tile_wall, vertical_ribs,
//     layered_courses, formwork_grid, floor_ledges, awnings (73A)), roofs (folded_roof, deep_eaves, thin_roof_slab, sawtooth_roof,
//     roof_garden, dome, pediment, tall_parapet) and service_towers, ramp.
// Where a move acts: `on` (facades: all, N S E W NE ..., long, short, front, back, ends, court, street), `levels`
// (all, ground, top, upper, lower, middle, "2-4", "3"), `corner` (NE SW ..., all), and the move's own place (the roof,
// the entrance). Order: the mass moves first (they shape the plan the building is made on), then the rest in the order
// written; `after` names a move this one must follow. Lengths in metres, shares 0..1, angles in degrees.
//
// Building Rules runs them (Rules::moves, set by ArchStyle's toRules from the style), so ArchStyle, the style sheet,
// the previews, BuildingFromMass and the arch.building node all show them; ArchMove and the arch.move node add moves.
// Plain C++ and openNURBS, no Qt.

#include <functional>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

namespace dn::arch::moves {

using Json = dn::json::Value;

// Puts the moves on the shared executor's table (once; every function below does it), each under "arch:" and its name
// ("arch:twist"), so a form language's move of the same name stays its own.
void ensureRegistered();
extern const char* const kArchPrefix;

struct Info {
    std::string op, group, what, whatZh;
    std::string stage;   // "mass" (on the rules, before the building) or "building"
    std::string where;   // what `on` / `levels` / `corner` mean for it
    std::string params;  // its parameters with their ranges ("width 0.1-0.6 m, count 1-12 ...")
    // Card 73A: how people ask for it (docs/案例笔记/手法索引.md): the effect seen, the situation it suits, the problem
    // it answers, each in English then Chinese ("... / ..."); find_styles and design_options match their words.
    std::string effect, situation, problem;
};
// The library, grouped (mass, plan, wall, skin, roof) in a fixed order. Internal follow-up steps are not listed.
const std::vector<Info>& library();
const Info* info(const std::string& op);
// describe_style kind=arch name=moves.
std::string movesText();

// A style's moves (its moves.ops), ordered (mass and plan moves first, `after` kept). False with why when they are not
// a list of moves, a move is unknown or `after` names no move.
bool movesOf(const Json& style, Json& ops, std::string& why);

// Building Rules' hook for the style's moves (Rules::moves); null when the style has none.
std::function<building::Building(const building::Input&, const building::Rules&, double, const std::function<building::Building(const building::Input&, const building::Rules&)>&)>
hookFor(const Json& style);

// A style with one more move appended to its moves layer (ArchMove, arch.move): `move` is {"op": ..., ...}.
bool withMove(const Json& style, const Json& move, Json& out, std::string& why);

// Card 74B: while set (on the thread that builds), each move's report line (Building::moves) is added here too, so a
// caller that builds through the arch.building node (apply_move) reads what each move did.
std::vector<std::string>*& reportLog();

}  // namespace dn::arch::moves
