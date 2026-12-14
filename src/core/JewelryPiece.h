// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66B (docs/commands/batch66_jewelry_language.md, "66B"): a jewelry piece in one step.
//   - Types (data/jewelry/types/*.json, schema.json is the format): each kind of piece - rings (solitaire, three-stone,
//     halo, eternity full and half, plain band, signet, cluster, crossover, split shank, tension), pendants (solitaire,
//     bezel, halo, tag, bail enhancer), earrings (stud, drop, hoop, ear cuff), bracelets (bangle, open cuff, wide cuff,
//     tennis), a brooch and a collar - as a skeleton: its parts, their proportions and relations, and which commands make
//     each. A type that card 66A seeded (data/jewelry_styles) names it as its "entry": the names, features and criteria
//     come from there, the type adds to them.
//   - build(): the piece made at any ring size (or inside diameter), centre stone, metal, and optionally in a 66A style
//     (its decorative moves laid over the type; its plates bent to the band). Every part a solid with its role (66A's
//     roles), the part of the skeleton it belongs to and its group (Band, Body, Setting, Stones, Decoration, Fittings),
//     so JewelryStyle's measures read it as made. Batch 18's functions make the gems, claws, rims and bands; 66A's moves
//     make the heads (runMoves).
//   - A size set: one design at several ring sizes or centre stones, side by side, each checked by a hook card 66E fills.
//   - Reading back: a piece JewelryPiece made reads its type and parameters from what it carries; a piece made by hand is
//     matched against every type's criteria and its ring size, stones and band read from its shape, saying what could
//     not be read.
//   - A short description of every piece (type, centre stone, metal, weight, moves) for AI, reports and configurators.
// Everything in millimetres (a piece is placed in the model's unit by whoever adds it). Plain C++, no Qt.

#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/JewelryStyle.h"
#include "core/StyleFit.h"

namespace dn::jewelry::piece {

using Json = dn::json::Value;

// ---------------------------------------------------------------- types

// Every type id, by family (ring, pendant, earrings, bracelet, brooch, collar), in file order within one.
const std::vector<std::string>& typeIds();
const std::vector<std::string>& families();
// The type as written (nullptr when no type has that id, alias or name, English or Chinese).
const Json* typeOf(const std::string& idOrName);
std::string typeIdOf(const std::string& idOrName);
// Its about: the 66A entry's (when it names one) with the type's own over it; always has name, name_zh, summary, group.
Json typeAbout(const std::string& id);
// Its criteria: the entry's and its own ({"id": ..., "recognition": {"criteria": [...]}}), for check style_fit.
Json typeCriteria(const std::string& id);
std::string typeFamily(const std::string& id);
// Every schema the type files follow (parts' kinds, families).
const Json& typeSchema();

// ---------------------------------------------------------------- parameters

// A piece's parameters: the type, a style (a 66A style id, optional), and values by name (ring_size "US:7" / "EU:54" /
// a diameter, inner (mm), centre (mm), cut, metal, band_width, band_thickness, profile, accent, ... any of the type's
// params). Unset values take the type's.
struct Params {
    std::string type, style;
    std::map<std::string, std::string> values;
};
// The option names as typed (RingSize, Centre, BandWidth ...) to the params' keys (ring_size, centre, band_width).
std::string keyOf(const std::string& option);
// JSON ({"type": ..., "style": ..., "values": {...}}) and back.
Json paramsJson(const Params& p);
bool paramsFromJson(const Json& j, Params& out, std::string* why = nullptr);
// "Type=halo RingSize=US:7 Centre=6.5": what an option line would make it again.
std::string paramsText(const Params& p);

// ---------------------------------------------------------------- building

// The groups the parts are put in (the node's outputs).
const std::vector<std::string>& groupNames();  // Band, Body, Setting, Stones, Decoration, Fittings

struct Built {
    Piece piece;                          // the parts with their roles, units and band (66A's Piece)
    std::vector<std::string> partOf;      // per part: the skeleton part it belongs to ("band", "centre", "halo" ...)
    std::vector<std::string> groupOf;     // per part: its group
    Params params;                        // with every value the type gives filled in
    std::string typeName, family;
    double innerDiameter = 0;             // mm (ring, bangle, collar, cuff, hoop)
    std::string sizeText;                 // "US 7 (17.35 mm inside)"
    double centre = 0;                    // the centre stone's width (mm), 0 without one
    std::string centreText;               // "6.5 mm round diamond, 1.03 ct"
    std::vector<std::string> moves;       // the moves made (the type's, then the style's)
    Weights weight;
    dn::form::FitResult fit;              // the type's criteria on it
    std::string description;              // the semantic text
    Json descriptionJson;
};
// The piece made in millimetres round the origin (a ring's finger along x, its top up +z; a pendant, earrings and a
// brooch facing +z; a collar lying in the xy plane). False with why when it cannot be.
bool build(const Params& p, Built& out, std::string& why, const std::atomic<bool>* cancel = nullptr);

// The short description (also in out.description after build).
std::string describe(const Built& b);

// ---------------------------------------------------------------- size sets

// One design at several ring sizes ("ring_size": "US:5", "US:6" ...), centre stones ("centre": "5", "6.5" ...) or any
// other value, laid out side by side along x with `gap` mm between their boxes.
struct SetItem {
    Params params;
    Built built;
    ON_3dVector offset;      // mm, from where build made it
    std::string label;       // "US 9" / "7.5 mm"
    std::string check;       // what the check hook said (empty without a hook)
};
// Card 66E fills this in: a production check run on every piece of a set (and of JewelryPiece); empty text: no problem.
using CheckHook = std::function<std::string(const Built&)>;
void setCheckHook(CheckHook hook);
const CheckHook& checkHook();
bool buildSet(const Params& base, const std::string& key, const std::vector<std::string>& values, std::vector<SetItem>& out,
              std::string& why, double gap = 6, const std::atomic<bool>* cancel = nullptr);

// ---------------------------------------------------------------- reading back

struct ReadBack {
    bool own = false;          // made by JewelryPiece: read from what it carries
    Params params;             // as read (own: exactly; by hand: what could be read)
    std::string type;          // the type (by hand: the best match; empty when none fits at all)
    std::vector<std::pair<std::string, double>> ranking;  // by hand: each type's share of criteria passed, best first
    std::vector<std::string> read, unread;  // what was read, what could not be ("metal: no way to tell from the shape")
    std::string text;          // the answer, for the command line
};
// The user text JewelryPiece puts on each part.
extern const char* const kParamsKey;  // "Jewelry.Params": the params JSON
extern const char* const kIdKey;      // "Jewelry.PieceId": one id for all the piece's parts
extern const char* const kPartKey;    // "Jewelry.Part": the skeleton part
extern const char* const kGroupKey;   // "Jewelry.Group"
extern const char* const kDescKey;    // "Jewelry.Description"
extern const char* const kPlaceKey;   // "Jewelry.Place": where the piece was put ("ox,oy,oz,xx,xy,xz,yx,yy,yz,scale")
// A piece (as JewelryStyle's measures read it, core/JewelryFit.h fromDocument) read back. `paramsText`: the params JSON
// one of its parts carries (empty for a piece made by hand).
ReadBack readBack(const Piece& p, const std::string& paramsText);

// The type's criteria measured on a piece, with the piece measures this card adds (band_open, band_strands, band_even,
// band_width, has_bail, has_post, has_pin) beside 66A's.
dn::form::FitResult typeFit(const Piece& p, const std::string& typeId);
// This card's measures on a piece (those that can be measured).
std::vector<std::pair<std::string, double>> pieceMeasures(const Piece& p);
std::vector<std::string> pieceMeasureNames();

// ---------------------------------------------------------------- pictures

// The views a type is drawn from: three for every family (a ring: three-quarter, through the finger, from above; a
// pendant: front, side, three-quarter ...).
std::vector<std::string> viewNames(const std::string& family);
// The request drawing a built piece from one of them (the 66A tile style: greys, no names).
DiagramRequest viewRequest(const Built& b, int view);

// Where a piece goes in a model: placed (mm to model units, then moved) - the transform and its text.
struct Place {
    ON_Plane frame = ON_Plane::World_xy;  // the piece's origin and axes in the model
    double scale = 1;                      // model units per mm
    ON_Xform xform() const;
    std::string text() const;
    static bool parse(const std::string& text, Place& out);
};

}  // namespace dn::jewelry::piece
