// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66C (docs/commands/batch66_jewelry_language.md, "66C"): the jewelry moves library, its materials and finishes.
//   - The moves: card 66A's eighteen (plate, centre, halo, milgrain ...) and the craft moves this card adds, about thirty
//     general jewellers' moves in five groups: shank and shoulders (cathedral, split, twisted, knife edge, tapered),
//     settings (halo, basket, pierced gallery from batch 47's tracery, hidden gallery), edges and surfaces (milgrain,
//     filigree, granulation, repousse, engraving, hammered, brushed, sandblast, oxidised, two-tone), form (organic cast,
//     geometric stepped, overlapping, woven, twisted wire). Each is its own function built from batch 18's functions
//     (ringShank, shankSection, standardGem / gemBrep, prongLayout, bezelSolid) and plain solids (plates, wires along
//     curves, domes), with a parameter range and a line in our own words. None is tied to a maker or a piece.
//   - Each move is registered on card 61A's shared move executor (core/FormMoves.h) as "jewelry:<name>", the way card
//     65B registered the architecture's moves as "arch:<name>": JewelryStyle's build runs a piece's moves through it, so
//     a move that cannot be made is said, and a run can be cancelled between moves. The piece being made is the run's
//     carried state.
//   - Materials: metal colours from data/jewelry/metals.json, stone colours from data/jewelry/gem_materials.json, and the
//     finishes (polished, matte, hammered, brushed, sandblast, oxidised) with their sizes. A part's finish shows as a
//     procedural texture in the viewport's Rendered mode (GlShaded, pattern "jewelry_finish") and as a light texture in
//     line drawings (core/DiagramMaterials.cpp, draw "finish"). Pictures: the Render Window, or a fixed view plus AI.
// Plain C++ and openNURBS, no Qt.

#include <string>
#include <utility>
#include <vector>

#include "core/JewelryStyle.h"
#include "opennurbs.h"

namespace dn::jewelry::moves {

extern const char* const kPrefix;  // "jewelry:"

struct Info {
    std::string name, group;   // group: piece, stones, band, setting, surface, finish, form
    std::string what, whatZh;  // one line in our own words
    std::string params;        // its parameters with their ranges ("wire 0.6-1.4 mm, angle 25-60 deg")
    std::string aliasOf;       // a second name for another move (filigree is wire_scrolls)
    std::string where;         // which pieces it works on ("ring, bangle": the band moves)
    bool craft = false;        // added by card 66C
};
// Card 66D: the style library's moves' lines (core/JewelryStyleMoves.cpp), added at the end of library().
void addStyleMoveInfo(std::vector<Info>& v);
// Every move the build layer knows, grouped, in a fixed order.
const std::vector<Info>& library();
const Info* info(const std::string& name);
// describe_style kind=jewelry name=moves.
std::string movesText();
// The moves on the shared executor's table (once).
void ensureRegistered();

// ---- materials

struct Finish {
    std::string id, name, nameZh, what;
    double size = 0;      // mm: a hammer facet, a brushing line's pitch, a grain ...
    double shade = 0;     // how much darker the metal reads (oxidised), 0..1
};
// polished, matte, hammered, brushed, sandblast, oxidised (data/jewelry/metals.json "finishes").
const std::vector<Finish>& finishes();
const Finish* finish(const std::string& id);
// A metal's colour (metals.json "colour"; a pale grey for one without), a stone's (gem_materials.json "colour").
ON_Color metalColour(const std::string& id);
ON_Color gemColour(const std::string& material);
// The colour a part is shown in: its stone's, else its metal's (its own or the piece's) with its finish's shade.
ON_Color partColour(const Part& part, const Piece& piece);
// The user text a part carries in the model for its look: Material ("hammered Gold 18K yellow"), Material.Pattern
// ("jewelry_finish/hammered": the viewport's texture), Jewelry.Finish, Jewelry.Metal. Nothing for a stone.
std::vector<std::pair<std::string, std::string>> partLook(const Part& part, const Piece& piece);
// In a line drawing (core/JewelryPreviews.cpp): the role that tints the part (a stone a mid grey-blue that stays apart
// from the white metal in greyscale; a two-tone part its metal), empty for plain metal; and its material name (a finish's
// texture), empty for none.
std::string drawingRole(const Part& part, const Piece& piece);
std::string drawingMaterial(const Part& part);

}  // namespace dn::jewelry::moves
