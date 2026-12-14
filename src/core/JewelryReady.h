// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66E (docs/commands/batch66_jewelry_language.md, "66E"): check jewelry_ready, whether a piece can be made. On a
// piece (core/JewelryStyle.h: its gems by their GemData, its metal parts by role) it checks against one way of making
// it (data/jewelry/production.json: lost-wax casting, printing in castable resin or wax, printing in metal):
//   - walls: each metal part's thinnest wall (ThicknessAnalysis's rays), where two parts meet or overlap not counted as a
//     wall (66C's bands are separate solids end to end, 66A's plates overlap the band); a bezel's or rim's own limit;
//   - prong, wire, bead and post diameters;
//   - stones: the gap between stones; a stone buried in metal that is not its setting (its seat not cut), a stone poking
//     out through the metal behind it, a holder cutting into a stone; nothing inside the finger;
//   - prongs: even or mirrored round their stone, the same height, reaching above the girdle and over its edge;
//   - the inside of a ring: no knife edge, and whether it is a comfort fit;
//   - parts that float free (not touching the rest: they would fall off the tree);
//   - overhangs past the process's angle (a print needs supports there) and where the sprues go (casting);
//   - the weight (metal parts together, overlaps once) and the carats.
// Each item says by how much and where (a point, and the part by its role and number or the object's name). Lengths
// in millimetres in the items; points in the model's units. Plain C++, no Qt.

#include <optional>
#include <string>
#include <vector>

#include "core/JewelryStyle.h"
#include "core/nodes/Json.h"

namespace dn::jewelry::ready {

using Json = dn::json::Value;

// One way of making a piece (data/jewelry/production.json).
struct Standard {
    std::string id = "casting", name = "Lost-wax casting", nameZh, about;
    double minWall = 0.6, goodWall = 0.8, minBezelWall = 0.45;
    double minProng = 0.6, prongRatio = 0.1, minWire = 0.5, minBead = 0.4, minPost = 0.8;
    double minProngSmall = 0.45, smallStone = 2.5;  // a stone under small_stone mm may hold with prongs down to this
    double stoneGap = 0.1, holderBite = 0.35, gripAbove = 0.15, gripOver = 0.1;
    double symmetryDeg = 12, heightSpread = 0.35;
    double edgeAngle = 80, comfortDome = 0.1, fingerClearance = 0.02;
    double overhangDeg = 0;  // 0: not printed
    bool supports = false;
    double sprueMin = 1.2, sprueMax = 3.5, sprueRatio = 1.2, spruePerMm3 = 350;
    double shrink = 1.5, loss = 5;
    bool casts() const { return sprueMax > 0; }
};
// Every process, in file order; by id or name (any case, a unique start); the default one.
const std::vector<Standard>& standards();
const Standard* standard(const std::string& idOrName);
const Standard& defaultStandard();
// "casting, resin_print or metal_print"
std::string standardNames();
// The table's text (the user's copy wins) and, for tests, read again.
void reloadStandards();

// One finding.
struct Item {
    std::string check;   // wall, prong, wire, bead, post, stone_gap, stone_seat, stone_through, holder_bite, finger, grip,
                         // symmetry, inside_edge, comfort, connected, overhang, sprues, weight, carats
    std::string level;   // "fail", "warn", "pass" or "info"
    std::string part;    // "band", "prong 3 of the 6.5 mm centre stone", "#12 Jewel / halo / prong" ...
    int partIndex = -1;  // in the piece's parts (-1: the piece as a whole)
    double value = NAN, limit = NAN, by = NAN;  // what was found, the limit, how far past it (mm or degrees)
    std::string unit = "mm";
    bool hasAt = false;
    ON_3dPoint at;       // model units
    std::string text;    // one line, with the numbers and where
};

// A sprue to put on for casting.
struct Sprue {
    ON_3dPoint at;       // on the surface (model units)
    ON_3dVector out;     // the way it leaves the piece (unit)
    double diameter = 0; // mm
    double feeds = 0;    // mm: the wall it feeds
    int partIndex = -1;
    std::string part;
};

struct Report {
    Standard standard;
    std::vector<Item> items;
    std::vector<Sprue> sprues;
    int fails = 0, warns = 0;
    double grams = 0, carats = 0, metalMm3 = 0;
    int gems = 0;
    std::string metalName;
    double seconds = 0;
    std::string fabrication = "cast";  // card 66G: the piece's (Piece::fabrication)
    bool ready() const { return fails == 0; }
    // "Lost-wax casting: 2 problems, 1 warning (wall: ...; grip: ...)"
    std::string summary() const;
    // Every item, one a line.
    std::string text() const;
    // The problems and warnings in one line (empty when there are none): what a JewelryPiece answer adds.
    std::string shortLine() const;
    Json json() const;
};

struct Options {
    std::string process;                 // empty: the default
    std::vector<std::string> partNames;  // per part, for the answer (empty: "<role> <n>")
    ON_3dVector up = ON_3dVector::ZAxis; // the way up as printed (overhangs)
    int most = 6;                        // items of one kind listed before "and N more"
};

// The checks on a piece (a JewelryStyle / JewelryPiece build, or fromDocument's). False with why when the process is
// unknown or the piece has no metal.
bool check(const Piece& p, const Options& o, Report& out, std::string& why);

// Where the sprues go on a piece (casting): on the thickest walls, away from the stones and settings, on the back or
// the outside of the band's bottom, one for every per_mm3 of metal and one for each part that floats free. Points in
// the piece's units. Also used by MakeReady's casting tree.
std::vector<Sprue> suggestSprues(const Piece& p, const Standard& s);

// JewelryPiece's check hook (card 66B, setCheckHook): every piece it makes, and each piece of a size set, checked for
// the default process; its short line goes in the answer.
void installPieceHook();

// A band found in a piece made by hand (no Jewelry.Band text): the largest metal part when it is a ring round a hole.
bool findBand(Piece& p);

}  // namespace dn::jewelry::ready
