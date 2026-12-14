// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66A (docs/commands/batch66_jewelry_language.md, "66A"): jewelry types and styles as data, and the four fixed test
// pieces they are judged on.
//   - The library: data/jewelry_styles/*.json (schema.json is the format), the same layered writing as the
//     architectural styles and the form languages (core/FormStyle.h): about (names, kind type or style, its blind-test
//     group, how it differs from its near relatives), piece (where a type is shown and its band), build (the moves that
//     make it, in order), recognition (3-5 criteria the shared check measures: core/JewelryFit.h). 66B fills in the
//     types, 66C the moves, 66D the styles; this card seeds the ones the blind baseline needs.
//   - The test pieces: a US 7 ring with a 6.5 mm round centre position, a 20 mm pendant frame, a pair of 12 mm earrings
//     and a 60 mm bangle. A style is shown on all four; a type on its own.
//   - build(): a type or style made on a test piece (or on a ring circle of the user's) with batch 18's own functions
//     (ringShank, standardGem / gemBrep, prongLayout / prongSolid, bezelSolid, layoutOnCurve) and the plain pieces they
//     sit on (plates, beads, wires along curves, domes): every part a solid with its role ("gem", "prong", "plate",
//     "bead", "wire" ...). 66B replaces the composing here with real one-step builders.
// Everything in millimetres; build() can place the piece in another frame and unit. Plain C++, no Qt.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/FormStyle.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::jewelry {

using Json = dn::json::Value;

// Card 66A's seed library (its twenty entries; card 66G registers the whole style library, JewelryStyleLibrary.h, as kind
// "jewelry" with dn::style::libraryOf).
const dn::style::Library& library();
const Json& schema();
// The library's ids by kind ("type" or "style"), in id order.
std::vector<std::string> idsOfKind(const std::string& kind);
// "type", "style" (or empty when the id is no entry).
std::string kindOfEntry(const std::string& id);
// The blind-test group an entry belongs to (about.group: "ring-types", "periods" ...), in the order first met.
std::vector<std::string> groups();
std::vector<std::string> groupMembers(const std::string& group);

// ---------------------------------------------------------------- test pieces

// ring, pendant, earrings, bangle.
const std::vector<std::string>& pieceNames();
// "ring, US 7 (17.35 mm inside), a 6.5 mm round centre position".
std::string pieceWhat(const std::string& name);
// The pieces an entry is shown on: a type its own (piece.on), a style all four.
std::vector<std::string> piecesOf(const Json& entry);

// One part of a piece.
struct Part {
    std::shared_ptr<const ON_Geometry> geometry;
    std::string role;  // gem, prong, bezel, head, shank, band, plate, step, bead, wire, scroll, relief, inlay, facet,
                       // bail, post, hoop, drop, rim
    int unit = 0;      // which unit of a pair it belongs to (earrings: 0, 1)
    // Card 66C: its surface finish (polished, matte, hammered, brushed, sandblast, oxidised; empty: polished) and, when it
    // is not the piece's, its metal (two-tone: data/jewelry/metals.json ids).
    std::string finish, metal;
    // Card 66D: a colour of its own (an enamel field, a pearl: "#rrggbb"), empty for metal.
    std::string colour;
    // Card 77N: laid on by the style over the type (Art Deco's lines of small stones on a three-stone ring): the type's own
    // criteria count the type's stones, not these.
    bool fromStyle = false;
};

// What the measures need to know of where the piece lies: each unit's face (origin at its centre position, z out of
// the face towards the viewer), how far its decorated face reaches, and for a ring or bangle the band's axis and inner
// radius.
struct Unit {
    ON_Plane face = ON_Plane::World_xy;
    double radius = 10;  // mm: the face's reach from its origin
};
struct Piece {
    std::string piece;            // ring, pendant, earrings, bangle (or "model": read from a document)
    std::string entry;            // the type or style it was made in
    std::vector<Part> parts;
    std::vector<Unit> units;
    bool hasBand = false;         // ring, bangle: the band round axis
    ON_Line axis;                 // the band's axis (through its centre)
    double innerRadius = 0;       // mm
    double scale = 1;             // model units per mm
    std::string metal = "18KY";   // data/jewelry/metals.json
    std::vector<std::string> notes;
    // Card 66G: how the piece is made, from its style's about.fabrication: "cast" (the default: lost-wax casting, every
    // part at casting's minimums) or "hand" (fabricated at the bench from sheet and wire: the parts as drawn, checked
    // against hand-work minimums; check jewelry_ready's "hand" process).
    std::string fabrication = "cast";
};

// Card 66G: an entry's fabrication ("cast" or "hand"; about.fabrication, inherited from its parent; "cast" when unset).
std::string fabricationOf(const Json& resolvedEntry);

// Where a ring is built: a ring circle (RingSize's inner circle: its plane's y axis is the top). Unset: the test ring.
struct Where {
    bool ringCircle = false;
    ON_Circle circle;   // model units
    double scale = 1;   // model units per mm
};

// The entry (resolved, its parents under it) made on a test piece. False with why when it cannot be (a type shown on
// another piece, a move that does not fit). A cancel flag stops it between parts.
bool build(const Json& entry, const std::string& piece, Piece& out, std::string& why, const Where& where = {},
           const std::atomic<bool>* cancel = nullptr);
// The same by id or name.
bool buildId(const std::string& idOrName, const std::string& piece, Piece& out, std::string& why, const Where& where = {},
             const std::atomic<bool>* cancel = nullptr);

// Its weight in grams (the metal parts' volume at the piece's metal) and carats (the gems'); and a short report of each
// gem kind (GemReport's lines).
struct Weights {
    double grams = 0, carats = 0, metalMm3 = 0;
    int gems = 0;
    std::string metalName;
    std::string gemLines;
};
Weights weights(const Piece& p);

// Card 66B (core/JewelryPiece.h): the moves run on one face of a piece made elsewhere (a ring of any size, a brooch, a
// cuff), the same moves as build() runs on a test piece. `face`: the panel's frame in the piece's millimetres (origin at
// its centre position, x along the band's top for a ring, z out of the face); `a`, `b`: its half sizes; `bandRadius`: a
// ring's or bangle's outer radius at the top (0: no band under the face; band_stones need out.axis set).
struct Panel {
    std::string piece = "ring";  // ring, pendant, earrings, bangle: the piece the moves are written for
    ON_Plane face = ON_Plane::World_xy;
    double a = 7, b = 5;
    std::string outline = "oval";
    double bandRadius = 0;
    int unit = 0;
    std::string seed = "own";
};
// What the moves left: the face's top, the centre stone (when one was set) and how far the face reaches.
struct PanelState {
    double top = 0;
    bool hasCentre = false, hasPlate = false;
    double centreWidth = 0, centreLength = 0, centreGirdle = 0;
    double reach = 0;
    int failed = 0;
};
// Runs the moves (a JSON array of build.moves entries) on the panel, adding their parts to `out` (unit `panel.unit`);
// `after` is called with each move's index once it has added its parts.
void runMoves(const Json& moves, const Panel& panel, Piece& out, PanelState* state = nullptr, const std::atomic<bool>* cancel = nullptr,
              const std::function<void(size_t)>& after = {});

// The moves the build layer knows (schema enum, and describe).
const std::vector<std::string>& moveNames();

}  // namespace dn::jewelry
