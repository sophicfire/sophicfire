// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F", item 2): parametric clasps - a lobster clasp, a spring
// ring, a toggle (ring and T bar) and a box clasp - sized by the chain's width, open or closed, made in their own frame
// so a command or node can put them on a chain's ends or on a piece's fittings.
//
// The frame: the clasp runs along +x; at the origin is the wire of the chain's end link it hangs from (a jump ring
// goes through it there, standing in the x-z plane), and at (length, 0, 0) the other end link's wire (on the mate's
// side). The clasp lies in the x-y plane (a necklace laid flat), z up. Every length is in model units; the shapes and
// proportions are our own, from general jewellery practice, not any maker's clasp.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::clasps {

enum class ClaspKind { Lobster, SpringRing, Toggle, Box };
const std::vector<std::string>& claspKindNames();
std::optional<ClaspKind> claspKindNamed(const std::string& text);

struct ClaspSet {
    ClaspKind kind = ClaspKind::Lobster;
    double chainWidth = 2;   // the chain's outside width: the clasp is sized from it
    double wire = 0;         // the chain's wire (0: a quarter of the width): the jump rings are sized from it
    double size = 0;         // the clasp's own length (lobster, box), diameter (spring ring, toggle ring); 0: by the chain
    double minWall = 0.5;    // the thinnest metal (the scale's least wall)
    bool open = false;
    bool jumpRings = true;   // a jump ring at each end, through the chain's end links
    double tol = 0.001;
};

struct ClaspPart {
    std::string role;  // body, gate, lever, spring, eye, jump, tag, ring, bar, link, box, tongue, catch
    std::unique_ptr<ON_Brep> brep;
};

struct Clasp {
    std::vector<ClaspPart> parts;   // the clasp's own half (it hangs from the origin)
    std::vector<ClaspPart> mate;    // the other half (the end ring, the toggle's ring, the box), from (length, 0, 0)
    double length = 0;              // from the one end link's wire to the other's, closed (the gap it bridges)
    double size = 0;                // the clasp's main size (as ClaspSet::size)
    std::string sizes;              // the sizes in words
    std::vector<std::string> checks;  // how its parts fit ("the bar is 1.7 x the ring's inside: it holds")
    bool fits = true;               // every check passed
    std::string why;
};

// The clasp's main size for a chain this wide (lobster and box: length; spring ring and toggle: the ring's outside
// diameter), never thinner than the least wall allows.
double claspSizeFor(ClaspKind k, double chainWidth, double minWall);
Clasp makeClasp(const ClaspSet& s);

}  // namespace dn::clasps
