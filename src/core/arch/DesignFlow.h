// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74D (docs/commands/batch74_design_moves_library.md, "74D"): the AI design flow, from a vague brief ("河边的小民宿",
// "70 年代板楼改造", "a bus stop in a small town") to a model with design intent. The plain part of intent op=design:
//   1) the brief read: the building type, its scale (storeys, a footprint and a height for its programme), the site and
//      the climate, each said with the words it came from, and what was assumed where the words say nothing;
//   2) a base style: the one given, else the library style the words name, else a quiet one for the type;
//   3) two or three signature moves (find_moves on the brief): best first, never two in conflict, never two in the same
//      slot (two roofs, two skins: the second would hide under the first), a needs_op one passed over with its
//      workaround, each with why it was chosen;
//   4) the values are then drawn by apply_move for the seed, sized to the mass (the entries' `fit`).
// Other move sets (the next candidate in a slot) are offered as the options to build with design_options.
// Plain C++, no Qt.

#include <functional>
#include <string>
#include <vector>

namespace dn::arch::design_flow {

// What the client gave: the brief in words and anything said by name (wins over the words).
struct Given {
    std::string say;
    std::string style;                                  // a library style's id (empty: chosen)
    std::vector<std::string> moves;                     // design moves chosen by id (empty: chosen)
    std::vector<std::string> typology, site, climate;   // the schema's words
    double width = 0, depth = 0, height = 0;            // metres (0: by the programme)
    int storeys = 0;
    int count = 2;                                      // how many signature moves (1..3)
};

// The brief as read.
struct Brief {
    std::string what;                                   // "a small house (a guesthouse)", "a slab block (a renovation)" ...
    std::vector<std::string> typology, site, climate;
    int storeys = 0;
    double width = 0, depth = 0, height = 0;            // metres: the mass made
    double groundStorey = 0, storeyHeight = 0;          // metres
    bool renovation = false;
    // Card 74C1: an existing building the words name ("老厂房", "一栋老砖楼", "an old warehouse"): its mass is tagged
    // existing (built in an existing manner, finish its material family), the new part made by the relation the words
    // say (stack: "加两层", "add two storeys"; roof: "新屋顶"; wrap: "套"; face: "立面"; inside: "室内"; front_back:
    // "扩建", and a conversion that says none). The size and storeys above are the existing building's.
    bool existing = false;
    std::string relation, finish;                       // finish: brick, render, stone, concrete
    int newStoreys = 0;                                 // stack: the storeys added
    // card 74I: the programme's kind of building, for the style and the moves
    std::string typeWords;                              // what find_styles reads it as ("kindergarten", "hotel resort")
    bool typologyLed = false;                           // a public programme (school, chapel, hotel ...): its signature is a typology move, not a facade
    bool monument = false;                              // a memorial, a museum: domes and pediments fit it
    std::string nextReading;                            // which reading of cases would give the library this type's moves
    // card 74J: the building's use for Building Rules (public, retail, office, residential; "" its own: homes), from the
    // programme and the words (a factory turned gallery is public): no balconies on a memorial or a gallery wing
    std::string function;
    // card 74K: a quiet public building (solid walls, upright punched windows: not a terminal's or a shelter's glass); a
    // programme whose own moves (the library's cases for it) are tried first; a memorial; a brief that names water for a
    // pool; a programme whose style is never traded (homes, guesthouses, hotels, kindergartens)
    bool quiet = false, ownMoves = false, memorial = false, water = false, keepStyle = false;
    std::vector<std::string> heard;                     // "河边 -> site riverside"
    std::vector<std::string> assumed;                   // "size 12 x 9 m (a small house's)"
};
Brief read(const Given& g);
// Card 74C1: whether the words name an existing building, and the relation and finish they say (intent op=mass tags its
// masses existing by it).
bool saysExisting(const std::string& say, std::string* relation = nullptr, std::string* finish = nullptr, int* newStoreys = nullptr);
// Card 74K: the tags intent op=design puts on the mass it makes for the brief (MassRoles' useOf reads them): its use
// (function:public), for a public or retail programme its storeys and their heights (storeys:1, ground_height:8,
// storey_height:8: a chapel is one tall storey), for a quiet public one its windows (window:punched, window_ratio:0.3).
// The trials build with the same.
std::vector<std::string> massTags(const Brief& b);

// The base style and why. Card 74I: with none given or named, find_styles on the brief's words, and the best style that
// is written for this type of building (its type word matched), of the last hundred years or still built, and for its
// storeys; neutral, said why, when none is.
struct StyleChoice {
    std::string id, why;
};
// Card 74J: `reject` (a style id -> why it does not do, "" when it does) passes over styles as the type filters do.
StyleChoice chooseStyle(const Given& g, const Brief& b, const std::function<std::string(const std::string&)>& reject = {});

// One move chosen.
struct Pick {
    std::string id, status, slot;
    std::string why;                                    // "effect: ... ; fits typology house, site riverside"
    std::vector<std::string> missing;                   // partial: what the executor lacks
    std::string workaround;
};
struct Choice {
    std::vector<Pick> moves;
    std::string note;                                   // card 74I: what the library lacks for this type (no typology move, nothing fits)
    std::vector<std::string> passed;                    // "deep-floating-eaves: a second roof move (coffered-landmark-canopy is the roof)"
    std::vector<std::vector<std::string>> options;      // other move sets, for design_options (B, C)
    std::string why;                                    // empty when fine; else why nothing could be chosen
    std::string wanted;                                 // card 74J: the move written for this programme (its cases), tried first; "" none
};
// `style` and `seed`: a candidate is tried on a box of the brief's size in that style with the moves chosen before it
// (Building Rules, simple detail) and taken only when its checks pass and the earlier ones' still do (step 5 done
// before the model is touched: a tile patch that finds no wall between a shelter's windows is passed over, said why).
Choice chooseMoves(const Given& g, const Brief& b, const std::string& style = "neutral", int seed = 1);

// The trial: the moves on a box of the brief's size, each move's checks ("" when built; else why not). Card 74I: on a
// shorter box of the same plan (3 storeys, or the fewest the moves are for) when no move's checks or sizes depend on the
// height; kept for the same moves, size, style and seed.
struct Trial {
    std::string why;
    std::vector<std::pair<std::string, std::vector<std::string>>> failing;  // move id, its failing checks in words
    double height = 0;                                                      // metres: the box tried
    int pieces = 0;                                                         // card 74I: the pieces built (how heavy the building is)
    // card 74K (`measure`): what the building as built shows: its window ratio, the share of its plan open in courts, its
    // terraces, how far its walls run past the mass (m), its open sides; -1 when not measured
    double windowRatio = -1, courtShare = -1, terraces = -1, wallBeyond = -1, openSides = -1;
};
// `full`: at the brief's whole height whatever the moves are (the test that the short box agrees with the whole one).
Trial trial(const std::vector<std::string>& ids, const Brief& b, const std::string& style, int seed, bool full = false, bool measure = false);
// True when one of the moves' checks or sizes depend on the height (tried at the whole height).
bool fullHeightTrial(const std::vector<std::string>& ids);

// The slot a move fills (mass, plan, wall, skin, roof, ground): its first op's group, or its style fields' layer.
std::string slotOf(const std::string& id);

// Card 74J: the style against the signature. A move that opens the building or lays a light roof (open sides, a thin
// roof, a roof plane, a wavy roof, a column forest) or puts its signature on the ground (a pool, a path, a sunken ring)
// must not be undone by the style (74C7: zhang-ke's thick stone walls, courtyard and terraces hid the column forest):
// why the style would hide one of the moves ("" when it does not). `b`: on the brief's mass (a court only where the plan
// holds one, terraces only on more than one storey).
std::string styleHides(const std::string& styleId, const std::vector<Pick>& moves, const Brief* b = nullptr);
// When the flow chose the style itself and it hides the signature: the best style that does not (else neutral), the
// moves chosen again in it, and both said in the style's why. A style given or named stays (its clash said in the note).
// True when the style changed.
bool styleForMoves(const Given& g, const Brief& b, StyleChoice& s, Choice& c, int seed);
// Card 74K: why the style hides the light or ground signature among the moves, measured on the building they make
// together (a trial build: its window ratio, courts, terraces, walls past the mass; a free form from the style); "" when
// it does not. styleForMoves decides by it.
std::string builtHides(const std::string& styleId, const std::vector<Pick>& moves, const Brief& b, int seed = 1);

// The brief, style and moves as text (intent op=design's answer opens with it).
std::string readingText(const Brief& b, const StyleChoice& s, const Choice& c);

}  // namespace dn::arch::design_flow
