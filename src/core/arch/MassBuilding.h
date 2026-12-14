// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59C (docs/commands/batch59_curved_architecture.md, "59C" item 2): BuildingFromMass in the document. A mass (a
// closed polysurface, an extrusion, a SubD, a mesh; several pieces together, as a pixel block's cells) is made into a
// building in one go:
//   - the building by rule on the mass itself (core/arch/BuildingRules.h, Rules::walls true): walls its own surface per
//     storey, windows by facade coordinates on it, its own top the roof, slabs on its true sections; on the layers
//     "Building::Walls", "::Glass" ... as the Building Rules node bakes them; the SubD or mesh mass stays as it is;
//   - 51A's floors (levels and mass slabs, cut at 1.2 m with the low-headroom part apart) for the schedule (51B) on
//     "Building from mass::Floor areas", a layer turned off (the building's own slabs are what is seen);
//   - a structure (52C's regular frame + skin, 52A's first suggestion, or a system by id), drawn and kept live by 52C.
// Everything carries the run's record (its id, the masses' lasting ids, a print of their geometry, the options): when a
// mass changes, refresh() makes the run again with the same options (the window calls it a second after the last change,
// as 52C's structure), and 51C design options are kept: a run on a mass in an option goes into that option.
// Our own code.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ObjectInfo.h"

namespace dn::arch::building {
struct Building;
}

namespace dn::arch::massbuilding {

constexpr const char* kRoot = "Building from mass";

struct Options {
    std::string style;             // a style id or name (empty: none)
    std::string function = "auto";
    int storeys = 0;               // 0: from the mass's height
    double storeyHeight = 0;       // the typical storey, model units (0: by the function or the style)
    std::string walls = "true";    // true (the mass's own surface) or upright (each storey an upright prism)
    std::string panels = "flat";   // flat or follow
    std::string window = "auto";
    std::string structure = "regular";  // regular (frame + skin), auto (52A's first suggestion), none, or a system's id
    bool floors = true;            // 51A floors for the schedule
    std::string detail = "full";   // full or simple
    bool together = true;          // all the masses one building (else each its own)
    bool live = true;
    bool hideMass = true;          // the mass hidden once built on (its surface is the walls'); a redo leaves it as it is
    // Card 59F: the facade (auto: a curtain wall on tall, large, public and curved buildings; curtainwall; windows) and
    // the curtain wall's module, fins and mullion width (model units; 0: 1.5 m, none, the system's own), system, double skin, grid, planarize.
    std::string facade = "auto";
    double module = 0, fins = 0, mullion = 0;
    std::string system = "unitized";
    bool doubleSkin = false;
    std::string grid = "auto";
    bool planarize = false;
    bool panelColours = false;     // the curtain wall's glass coloured by panel kind (flat, cold-bent, curved or folded)
    // Card 48D: the mullions by a dynamic symmetry armature (Division=Dynamic Root= Armature= Pick=).
    std::string division = "module", root = "auto", armature = "basic", pick;
    std::string toText() const;
    static Options parse(const std::string& text);
};

struct Result {
    bool ok = false;
    std::string why;
    std::string said;                  // the answer (one paragraph)
    std::vector<ObjectId> objects;     // made (pieces, floors, levels, structure)
    std::vector<std::string> runs;     // run ids
    int buildings = 0, storeys = 0, faces = 0, formFacades = 0;
    double gfa = 0, low = 0;           // model units squared
    // Card 59F: the curtain walls' panels (flat, within cold-bent glass, curved or folded) and glass (model units squared).
    int panels = 0, flat = 0, coldBent = 0, curved = 0;
    double glassArea = 0;
    std::vector<std::string> outside;  // parts standing out of the mass ("8F core by 0.42 m")
};

// The building on these masses (inside the caller's undo step). `runId` empty: a new run.
Result make(Document& doc, const std::vector<ObjectId>& masses, const Options& o, const std::string& runId = {});

// Masses BuildingFromMass takes: closed breps, extrusions, SubD, closed meshes.
bool isMass(const Object& o);

// Card 59G: the pieces one MassForm / intent op=mass run made to be built on (a pixel block's cells, stacked boxes)
// carry one block id ("mass.block"): tagBlock marks them; withBlock gives the masses with the rest of their blocks
// (untagged cells named "Mass / cell ...": the cells touching them, cell by cell), `added` how many were added.
// BuildingFromMass makes one building of a whole block when one of its cells is given (scoring 59E-2 built on one cell).
// `form`: the 59D form they were made with (flow, sweep ...), kept as "mass.form" (check curved reads it).
void tagBlock(Document& doc, const std::vector<ObjectId>& pieces, const std::string& form = {});
std::vector<ObjectId> withBlock(const Document& doc, const std::vector<ObjectId>& masses, int* added = nullptr);

// Card 59G: what read_building says of the buildings BuildingFromMass made: each run's storeys (level, height, floor
// area, the part under 2.2 m clear), the facade (curtain wall: its panels by kind, glass and spandrel areas, module,
// grid; or windows), the roof (slope, walkable, railings), the 51A floors and rooms where they exist. Model units for
// lengths, m2 for areas. Empty (a null Info) when there is none.
// Card OPT-AREA: `counts` (design options: options::modelFilter or optionFilter) leaves the other schemes' pieces and
// floors out; null reads every object.
Info reading(const Document& doc, const std::function<bool(const Object&)>& counts = {});

// The runs whose masses changed since they were made.
std::vector<std::string> stale(const Document& doc);
// Makes those again (inside the caller's undo step); a run whose masses are gone is left as it is. How many; `said`
// gets a line for each.
int refresh(Document& doc, std::string* said = nullptr);

// Card 72F (core/SpaceGraph.h): each BuildingFromMass run's building made again in memory from its masses and options,
// nothing added to the document: its storeys, flats, cores and glass (the flats and the storeys' floors are not baked).
// `among` not empty: only the runs one of whose pieces or masses is in it. Runs whose masses are gone are left out.
struct Remade {
    std::string run;
    std::shared_ptr<const dn::arch::building::Building> building;
    double wall = 0;                   // the outer walls' thickness, model units
    std::vector<ObjectId> masses, pieces;
};
std::vector<Remade> remake(const Document& doc, const std::vector<ObjectId>& among = {});

}  // namespace dn::arch::massbuilding
