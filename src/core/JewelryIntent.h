// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66G (docs/commands/batch66_jewelry_language.md, "66G"): one sentence makes one piece. MCP's intent op=jewelry
// reads a sentence, Chinese or English ("an Art Deco three-stone ring, 1 ct centre, platinum" / "装饰艺术风格的三石戒，
// 主石 1 克拉，铂金"), for:
//   - the kind of piece: card 66B's 26 types by their names, Chinese names and aliases (or a family word: "ring",
//     "pendant", "earrings", "bracelet" ... taking that family's plainest type, said as assumed);
//   - the style: the 45 entries of the jewelry style library (card 66D) by name, Chinese name and alias;
//   - the centre stone: carats (converted to the cut's width by batch 18's carat weights) or millimetres, and its cut;
//   - the metal (platinum, 18K white / yellow / rose, silver ...) and a ring size (US 7, size 7, EU 54, 港码 14 ...).
// What the sentence does not say is the type's own value, listed as assumed. The result is a JewelryPiece command line
// (core/JewelryPiece.h's Params): the bridge runs it, then check jewelry_ready, and answers what was built, what was
// assumed and whether it can be made. Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/Jewelry.h"
#include "core/JewelryPiece.h"

namespace dn::jewelry::intent {

struct Parsed {
    std::string sentence;
    piece::Params params;            // type, style, values (centre, cut, metal, ring_size)
    std::string typeName, styleName; // as the library names them
    std::string family;              // ring, pendant, earrings, bracelet, brooch, collar
    double carats = 0;               // as said (0: not said)
    double centreMm = 0;             // the centre's width (said, or from the carats; 0: the type's)
    std::string fabrication = "cast";// the style's (cast or hand)
    std::vector<std::string> heard;  // what was read from the sentence ("type three-stone (\"三石戒\")" ...)
    std::vector<std::string> assumed;// what it did not say, and the value taken
    std::vector<std::string> unused; // said but not used by this type (a stone size on a plain band ...)
    std::string why;                 // empty when a piece can be made
    bool ok() const { return why.empty(); }
    // "JewelryPiece Type=three-stone Style=art-deco Centre=6.42 Cut=Round Metal=Pt950 RingSize=US:7"
    std::string command() const;
    // One paragraph: built (type, style), from what was heard, what was assumed.
    std::string summary() const;
};

// Reads the sentence. Arguments the client gave by name (type=, style=, carat=, metal=, ring_size=) win over the
// sentence's words (empty: not given).
struct Given {
    std::string type, style, metal, ringSize, cut;
    double carat = 0, centre = 0;
};
Parsed parse(const std::string& sentence, const Given& given = {});

// The width (mm) a stone of this cut weighs `carats` at (batch 18's proportions and diamond density).
double widthForCarats(dn::GemCut cut, double carats, const std::string& material = "Diamond");

}  // namespace dn::jewelry::intent
