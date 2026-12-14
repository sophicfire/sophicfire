// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): the four scales of the scale-free tools, read from
// data/scales.json (built in; a copy at <settings>/scales.json wins). A scale sets only defaults (sizes, gaps,
// clearances, thicknesses, the default piece, the material, the check standards), never the method: every tool runs the
// same steps at every scale.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;

namespace scales {

struct KeepSize {
    std::string name;  // "storey"
    double value = 0;  // in the scale's unit
};

// One scale. Lengths are in the scale's own unit (`unit`: "mm" or "m"); `toMm` takes them to millimetres.
struct Scale {
    std::string id;       // "Jewelry", "Product", "Sculpture", "Architecture"
    std::string name, nameZh, about;
    std::string unit = "mm";
    double toMm = 1;
    double size = 1.5, sizeMin = 1.0, gap = 0.2, margin = 0.1, step = 0.05;
    double clearance = 0.05, minThickness = 0.6, bead = 0.5;
    double holder = 0.7, wall = 0.5, lip = 0.2;
    double above = 1, through = 3, holeRatio = 0.5;
    std::string piece = "gem";  // gem, disc, dome, ball
    double pieceHeight = 0.6;   // share of the size
    double sink = 0;            // share of the piece's height below the surface
    std::string material;
    double density = 1;         // g/cm3
    std::string weightUnit = "g";
    // check standards
    double minWall = 0, minHolder = 0;
    std::string balance = "stands";  // "stands" or "hangs": what Balance checks by default
    double maxTilt = 0, minMarginRatio = 0, minTipAngle = 0;
    std::string balanceRule;
    // ScaleKeep
    bool keepHeights = false;
    std::vector<std::string> keepNames;  // parts named with one of these words keep their size
    std::vector<KeepSize> keep;
    // Card 66S-2: the defaults of Ornament, Relief, Lattice, TextOn, Dome and Hinge ("made" in data/scales.json).
    // Lengths in the scale's unit; a scale without them takes values worked out from its bead and min_thickness.
    struct Made {
        std::string motif = "Milgrain";            // Ornament's motif when none is asked for
        double reliefDepth = 0.3, reliefTile = 8;  // Relief: how high white stands, one picture's repeat
        double cell = 2.5, frame = 0.6, panel = 0.8, smooth = 0.35;  // Lattice: cell across, bar, sheet, corner rounding (share)
        double textHeight = 1.2, textRaise = 0.5, textDepth = 0.2;   // TextOn: letter height, raised, engraved
        double domeRise = 0.35, domeShell = 0.6;   // Dome: height as a share of the span; wall (0: solid)
        double knuckle = 2.0, pin = 0.8, play = 0.05, knuckleGap = 0.1;  // Hinge: knuckle and pin across, pin play, gap between knuckles
        int knuckles = 3;                          // Hinge: knuckles in one hinge (odd)
        double hingeLength = 0;                    // Hinge: one hinge's length (0: the whole axis, one hinge)
    } made;
};

// All four, in the order written (Jewelry, Product, Sculpture, Architecture).
const std::vector<Scale>& all();
// By id or Chinese name (any case, a unique start is enough); null for none.
const Scale* find(const std::string& text);
// The Jewelry scale (batch 18's jewelry commands are tools at this scale).
const Scale& jewelry();
// "Jewelry, Product, Sculpture or Architecture"
std::string names();

// The text read: <settings>/scales.json when there is one, else the built-in data/scales.json.
std::string scalesText();
// Tests: read this file instead (empty: back to the usual places). The table is read again.
void setScalesFile(const std::string& path);

// The factor taking the scale's lengths into a model in `units`.
double toModel(const Scale& s, ON::LengthUnitSystem units);
double toModel(const Scale& s, const Document& doc);
// Grams to the scale's weight unit (g, kg, t).
double gramsToWeightUnit(const Scale& s, double grams);

// The scale a target of this size (its bounding box's diagonal, in mm) reads as: under 80 mm Jewelry, under 1.5 m
// Product; past that Architecture in a model in metres (or feet), else Sculpture under 12 m. What Scale=Auto picks.
const Scale& guessFromSize(double diagonalMm, bool modelInMetres = false);

// A length of the scale in the model's unit, written for a person: "0.2 mm", "0.06 m" (model units, short).
std::string lengthText(double modelLength, ON::LengthUnitSystem units);

}  // namespace scales
}  // namespace dn
