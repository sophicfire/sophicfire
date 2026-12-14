// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F"): a whole chain - links along a curve (core/JewelNodes.h's
// chain), its clasp (core/Clasps.h) bridging the gap of a closed chain or hung on an open chain's end, end caps for rope
// and box chains - and the defaults each scale gives the Chain, Clasp, NamePendant and NameRing commands and nodes.
// Shared by the commands and the nodes. Lengths in model units.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Clasps.h"
#include "core/JewelNodes.h"
#include "opennurbs.h"

namespace dn {
namespace scales {
struct Scale;
}

namespace chainpieces {

// The defaults of card 66F at a scale, in the scale's own unit (data/scales.json's units: mm, or m for Architecture).
// Kept here rather than in data/scales.json so this card does not change a shared table; the same values every run.
struct Defaults {
    double chainWidth = 2;       // a link's outside width
    double chainLength = 450;    // a necklace (laid as a loop when no curve is given)
    std::string clasp = "Lobster";  // "None" at the scales where chains are fixed, not fastened
    double letterHeight = 8;     // a name pendant's capital height
    double letterThickness = 0.8;
    double minStroke = 0.6, minCounter = 0.5, minGap = 0.4;  // cast or cut letters
    double engraveStroke = 0.15, engraveDepth = 0.2, raise = 0.4;  // a name ring's letters
    double ringInner = 17.32, ringWidth = 4, ringThickness = 1.6;  // a name ring's band (US 7)
    double ringLetter = 2.2;     // a name ring's letter height
};
// The scale's defaults, already in model units (k: the scale's factor into the model's units).
Defaults defaultsFor(const scales::Scale& s, double k);

const std::vector<std::string>& claspChoices();  // None, Lobster, SpringRing, Toggle, Box

// A loop for a chain of `length` laid flat when no curve is given: an oval, 0.8 as wide as tall, its top (where the
// clasp goes) at the start, in the plane's x-y.
std::unique_ptr<ON_Curve> necklaceLoop(double length, const ON_Plane& plane);

struct ChainBuild {
    jewelnodes::LinkKind kind = jewelnodes::LinkKind::Cable;
    double width = 2;            // outside width (sets the wire, unless wire > 0)
    double wire = 0;
    double length = 0;           // the whole length, clasp included (0: the curve's)
    std::optional<clasps::ClaspKind> clasp;  // none: a closed curve gives an endless chain
    bool open = false;           // the clasp open
    double minWall = 0.5;        // the scale's least wall (clasps, end caps)
    double tol = 0.001;
};
struct BuiltPart {
    std::string role;  // link, cap, clasp roles (body, gate, lever, ring, tag, jump, eye, bar, link, thumb, tongue, box)
    std::unique_ptr<ON_Brep> brep;
};
struct ChainBuilt {
    std::vector<BuiltPart> parts;
    int links = 0;
    double wire = 0, width = 0, pitch = 0;
    double length = 0;            // end to end along the chain, clasp included
    std::vector<jewelnodes::ChainClash> clashes;
    double minBend = 0;
    std::string claspSizes;
    std::vector<std::string> claspChecks;
    bool closed = false;          // the chain goes round (with or without a clasp)
    // An open chain with no clasp: its free ends (the end wire a ring is centred on, the way out, the end's normal).
    bool freeEnds = false;
    ON_3dPoint hook[2];
    ON_3dVector out[2], across[2];
    std::string why;
};
ChainBuilt buildChain(const ON_Curve& path, const ChainBuild& b, const ON_3dVector* up = nullptr);
// Clashes in words: "links 12 and 13 at 14.2 along (bend 3.1 mm) by 0.12; ... the chain lies round 4.5 at the least".
std::string clashText(const std::vector<jewelnodes::ChainClash>& c, double minBend, const std::string& units, int most = 5);

// A clasp put in place: its frame (origin on the one end wire, x towards the other, z up) taken to `to`.
void placeClasp(clasps::Clasp& c, const ON_Plane& to);

}  // namespace chainpieces
}  // namespace dn
