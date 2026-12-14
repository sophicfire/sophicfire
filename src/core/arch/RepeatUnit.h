// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C3 (docs/commands/batch74_design_moves_library.md, "74C3 完成"): repeat_unit, one unit (a mass, and the
// building the style makes on it) repeated `count` times by a rule, the massing step the ArchDaily rounds found in
// about nine cases of five types (guest rooms stepping down a slope, cabins scattered on a hillside, wings grouped
// round courts, shelters along a street, classrooms round a yard). The arrangements:
//   step_down     a row down the fall line (toward, or the terrain's): each unit `drop` lower, jogged `jog` sideways
//                 left and right, the last turned `turn_last` to the view;
//   scatter       inside a plot, centres `spacing` [min, max] apart (nearest neighbour), each turned within `rotate`;
//   groups        `per_group` units round a court in the shape L, U or ring, the groups in a row, each turned `turn`;
//   line          along a path (straight along the unit, an arc of `radius`, or points), `spacing` apart, each unit's
//                 length stretched by `stretch` (a station's length);
//   radial        round a yard of `radius`, each unit turned to face its middle (over `sweep` degrees);
//   stagger_line  side by side, each stepped back `stagger` (a diagonal of rooms).
// Each unit stays clear of the others (`clear`), never overlaps; `follow`: terrain (a Terrain object under the units:
// each sits at the ground's height at its middle; step_down follows its fall line) or slope (`grade` toward `toward`);
// small variation per unit by the seed (`vary_height` a share of the height, `vary_turn` degrees). `link`: walkway
// joins the units with a covered walk (round 3's 65: about 2.5 m wide, 2.9 m high, posts every 3 m).
//
// Where it is said: the style's `repeat` layer (a design move sets repeat.arrange, repeat.count ...), laid over by the
// mass's own: its attribute "repeat" or its object's tag repeat:<arrange>[,key=value ...] (repeat:scatter,count=5,
// spacing=30..50) or user text Arch.Repeat (the same, or JSON). Lengths in metres (model units: `unit` a metre), angles
// in degrees. Building Rules (the arch.building node) builds each unit as a building of its own in the style.
// Plain C++ and openNURBS, no Qt.

#include <string>
#include <utility>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

namespace dn {
class Document;
struct Terrain;
}  // namespace dn

namespace dn::arch::repeat {

using Json = dn::json::Value;
namespace bld = dn::arch::building;
using Pt = bld::Pt;

// step_down scatter groups line radial stagger_line
const std::vector<std::string>& arrangements();

// A range [lo, hi] (a single number: both).
struct Range {
    double lo = 0, hi = 0;
    bool set = false;
};

struct Spec {
    bool on = false;
    std::string arrange;
    int count = 0;                 // 0: the arrangement's own (step_down 5, scatter 5, groups 9, line 4, radial 6, stagger_line 4)
    Range countRange;              // as written, when a range (drawn with the seed)
    // step_down
    Range drop{0.4, 1.4, false}, jog{0.5, 1.0, false};
    double turnLast = 25;          // degrees, the last unit
    double gap = -1;               // metres between the units in a row (-1: 0.3 step_down, 0 stagger_line, 0.6 groups)
    std::string toward;            // the fall line, downhill (N, SE ... or degrees); "": S, or the terrain's fall
    // scatter
    Range spacing;                 // centre to nearest centre, metres ("": 3-5 x the unit's long side)
    Range rotate{-20, 20, false};  // degrees
    double plot = 0;               // the plot's side in metres (0: from the count and spacing)
    // groups
    std::string shape = "U";       // L U ring
    int perGroup = 0;              // 0: L 2, U 3, ring 4
    Range turn{5, 15, false};      // each group turned (alternately left and right)
    double groupGap = 8;           // metres between groups
    // line
    std::vector<Pt> path;          // metres from the unit's middle (east, north); empty: straight along the unit
    double radius = 0;             // line: an arc of this radius (+ left, - right); radial: the yard's radius (0: fitted)
    Range stretch{1, 1, false};    // each unit's length times this
    // radial
    double sweep = 360;
    // stagger_line
    double stagger = 3;
    // every arrangement
    double varyHeight = 0;         // share: each unit's height 1 +- this
    double varyTurn = 0;           // degrees: each unit turned +- this more (scatter: rotate)
    double clear = -1;             // metres kept between units (-1: the gap, at least 0.2)
    std::string follow = "none";   // none, terrain, slope
    double grade = 0.15;           // follow slope: rise over run toward `toward`
    int seed = 1;
    std::string link = "none";     // none, walkway
    double linkWidth = 2.5, linkHeight = 2.9;
    double reach = 0;              // metres the built unit stands out past its mass (eaves, a veranda; Building Rules
                                   // sets it from one unit made in the style): kept clear twice over between units
    std::vector<std::string> from; // where it was said: style, mass
};

// Reads a repeat object (the style's layer, or Arch.Repeat as JSON) over `s`. False with why (a wrong word or value).
bool fromJson(const Json& o, Spec& s, std::string& why);
// Reads a tag or attribute text "repeat:scatter,count=5,spacing=30..50" (or "scatter count=5 ...") over `s`.
bool fromText(const std::string& text, Spec& s, std::string& why);
// The spec for a mass: the style's layer, then the mass's attribute, its tags and user text laid over. Notes say what
// was wrong (that part left out).
Spec specFor(const Json* style, const std::string& massAttr, const std::vector<std::string>& tags,
             const std::vector<std::pair<std::string, std::string>>& userStrings, std::vector<std::string>& notes);
// The tag that says `s` (intent op=design puts it on the mass): "repeat:scatter,count=5,spacing=24..36,...".
std::string tagOf(const Spec& s);

// Where one unit goes: its middle, turned `turn` degrees from the unit as given, its length stretched, its foot at z0.
struct Placed {
    Pt centre;
    double turn = 0, stretch = 1, heightScale = 1, z0 = 0;
    int group = 0;
};
struct Arrangement {
    bool ok = false;
    std::string why;
    std::vector<Placed> units;               // the first is the unit as given (scatter, step_down ...) or the line's first
    std::vector<std::pair<int, int>> links;  // the units a walkway joins
    std::vector<std::string> notes;
    std::string summary;                     // "scatter: 5 units, nearest 31-47 m, turned -18..16 deg"
};
// The units for one mass (its footprint and foot in model units, `unit` model units a metre). `terrain`: the ground
// under it (null: none).
Arrangement arrange(const Spec& s, const bld::Input& in, double unit, const dn::Terrain* terrain);
// The mass moved to one unit's place.
bld::Input placed(const bld::Input& in, const Placed& p);
// The covered walk between the linked units (slab, posts, roof), closed solids; kinds walkway, walkway_post,
// walkway_roof.
std::vector<bld::Piece> walkway(const Spec& s, const std::vector<bld::Input>& units, const std::vector<std::pair<int, int>>& links, double unit);
// Is this a walkway piece's kind?
bool isWalkwayKind(const std::string& kind);
// Do two plans come nearer than `clear` (or overlap)? Model units.
bool tooNear(const bld::Ring& a, const bld::Ring& b, double clear);

// The ground of a document under a point: its first Terrain object that covers (x, y); null when none.
const dn::Terrain* terrainUnder(const dn::Document& doc, double x, double y, dn::Terrain& keep);

// What repeat_unit does, for describe_style name=repeat and the guide.
std::string text();
// The measures on a building's pieces (core/arch/ArchFit.h): unit_count, unit_spacing, unit_spread, unit_turn,
// step_drop. Done once; ArchStyle's library does it when it starts.
void registerMeasures();

// read_building's units section: each repeated set (the pieces carrying Arch.Unit), its arrangement, every unit's
// middle, foot and size, the nearest spacing and the drops. Null when nothing is repeated.
Json reading(const dn::Document& doc);

// Card 74C3: intent op=design: the words of a brief that say one unit repeated ("散落的小屋", "顺坡一间间降下去",
// "a row of shelters along the road", "classrooms around a yard"): the arrangement, and the unit's size (metres) and
// what it is when the words name one.
struct Heard {
    bool on = false;
    Spec spec;
    std::string unit;                // "a cabin", "a classroom", "a guest room" ...
    double width = 0, depth = 0, height = 0;
    std::vector<std::string> words;  // "散落 -> scatter"
};
Heard heard(const std::string& say);

}  // namespace dn::arch::repeat
