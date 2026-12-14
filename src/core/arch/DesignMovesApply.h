// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74B (docs/commands/batch74_design_moves_library.md, "74B"): apply_move: a design move (DesignMoves.h) run on a
// mass, or on a building ArchStyle / BuildingFromMass / an earlier apply_move made, in the document. The building is
// made again as ArchStyle makes it (Building Rules with a style on its Style input): its style (the building's own, or
// the one given, or neutral) with the moves applied to it before (kept on its pieces, user text Arch.Moves) and this
// one laid over; the building made before on those masses is taken away, the masses hidden. The caller opens the undo
// step (one step for the whole). The answer: the values drawn, every unit's state (awnings, shutters) as the executor
// drew it, what each executor move did, and the entry's checks measured on what was made.
// Plain C++ and openNURBS, no Qt.

#include <cstdint>
#include <string>
#include <vector>

#include "core/arch/DesignMoves.h"
#include "core/arch/StateDraw.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::arch::design_moves {

struct ApplyArgs {
    std::string id;            // the design move
    std::uint64_t target = 0;  // a mass (closed solid) or one object of a building
    std::string style;         // the style to build in (empty: the building's own, else neutral)
    int seed = 1;
    Json params = Json::object();  // {"<step>.<key>": value} or {"<key>": value}
    // Card 74I: design moves laid under this one in the same build (each with this seed), after the ones already on the
    // building: intent op=design builds its two or three moves once instead of once a move.
    std::vector<std::string> under;
};

struct Applied {
    bool ok = false;
    std::string why;
    Resolved r;                          // the values drawn
    std::string style;                   // the style built in
    std::vector<Json> stack;             // every design move on the building now ({"move", "seed", "params"}), in order
    std::vector<dn::ObjectId> masses, made;
    int replaced = 0;                    // objects of the building made before, taken away
    std::vector<std::string> moveLines;  // what each executor move did (Building Rules' move report)
    std::vector<std::string> gaps;       // what could not be made
    std::vector<dn::arch::states::UnitRecord> units;  // each unit's drawn state (this move's ops)
    std::vector<CheckResult> checks;
    std::vector<std::pair<std::string, std::vector<Pick>>> underPicks;  // card 74I: the values drawn for the moves laid under
    std::vector<std::pair<std::string, std::vector<CheckResult>>> others;  // card 74D: the earlier moves' checks on what was made now
    MassSize size;                     // card 74D: the masses' size the fit steps were drawn for (metres)
    std::string text;                   // the answer, for the client
};

// Runs the move in the document (inside the caller's undo step). On failure nothing is changed and `why` says why
// (a needs_op entry is refused with what it lacks and the workaround).
Applied apply(dn::Document& doc, const ApplyArgs& a);

}  // namespace dn::arch::design_moves
