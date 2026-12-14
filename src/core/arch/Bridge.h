// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C9 (docs/commands/batch74_design_moves_library.md, "74C9 完成"): footbridges, a bridge as a kind of building.
// The signature the third ArchDaily round read in nine footbridges (docs/案例笔记/第三轮汇总.md, 步行桥): the path
// (straight, arched, an S, a chain of rings), its side girders standing up as the parapets (solid, a truss or slats,
// their top line flat or swelling at mid-span), landings or stairs at both ends, few supports (the abutments alone, piers,
// raked piers, a pylon with cables) and one accent (a row of fins in a colour gradient, often bent over the deck; a light
// line along the parapets). Our own geometry, from the general way such bridges are built, never from a work.
//
// The style move `bridge` (StyleMoves.h; ArchMove Move=bridge, apply_move, arch.building) makes it on a mass: the mass's
// long side is the span (its two short ends the landings), its short side the deck's width; or a path given as plan
// points. The building Building Rules made on the mass is taken away: the bridge is the building. Lengths in metres.
// Plain C++ on openNURBS (no Qt).

#include <memory>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

namespace dn::arch::bridge {

using Json = dn::json::Value;
namespace bld = dn::arch::building;

// What the bridge is (model units; `m` model units a metre).
struct Spec {
    std::string shape = "straight";   // straight | arch | s_curve | ring_chain
    bld::Pt a, b;                     // the landings (the deck's ends) in plan
    std::vector<bld::Pt> path;        // a path of plan points (from a to b) instead of the shape's own
    double foot = 0;                  // the landings' ground
    double width = 4, thickness = 0.3;
    double rise = 0;                  // the deck's rise at mid-span (an arch, or a straight deck's camber)
    double height = 0;                // the deck's ends over the landings' ground (an overpass)
    double depth = 3;                 // the ground under the span below the landings' (a river's bed, a valley)
    std::string over = "river";       // river | road | valley | ground (what is drawn under it)
    double parapet = 1.2;             // the side girders' top over the deck
    double wall = 0.3;                // the side girders' thickness
    double below = 0.4;               // how far the side girders reach under the deck's underside
    std::string web = "solid";        // solid | truss | slats
    std::string top = "flat";         // flat | arch (the girders' top line swells at mid-span)
    double swell = 0;                 // top arch: the extra height at mid-span
    std::string support = "abutments";  // abutments | piers | raked_piers | cable | none
    int count = 0;                    // piers, raked pairs or rings (0: from the span)
    double spacing = 25;              // piers: the bay
    double tilt = 25;                 // raked piers: degrees off upright
    std::string landing = "level";    // level | stair | ramp (down from the deck's ends to the ground)
    std::string material = "style";   // style | white | timber | weathering | concrete | green
    double radius = 0;                // ring_chain: the largest ring's outer radius (0: from the span)
    double amplitude = 0;             // s_curve: how far the path swings to each side (0: from the span)
    bool water = true;                // river: water and banks drawn
    bool light = false;               // a light line along the parapets' inner face
    struct Fins {
        bool on = false;
        double spacing = 0.9, height = 1.5, depth = 0.25, thick = 0.06, gap = 0.8;
        bool over = false;                    // bent over the deck to meet (a gap at the crown)
        std::vector<std::string> colours;     // "#rrggbb" along the span (a gradient); empty: the parapets'
    } fins;
    double m = 1, tol = 0.001;
};

// One solid of the bridge: its part (Building Rules'), its kind ("bridge deck", "bridge parapet" ... with "#rrggbb"
// when it carries its own colour) and the solid.
struct Piece {
    bld::Part part = bld::Part::Wall;
    std::string kind;
    std::unique_ptr<ON_Brep> brep;
};

struct Made {
    std::vector<Piece> pieces;
    double span = 0, rise = 0, parapet = 0;  // model units
    int supports = 0;                        // between the ends (piers, raked pairs, pylons)
    std::string summary;
    std::vector<std::string> notes;
};

// The spec from a move's parameters on a mass whose plan box is `box` and whose ground is `foot`. False with why when
// a parameter cannot be read (an unknown shape, a path of fewer than two points ...).
bool specFrom(const Json& mv, const bld::Region& footprint, double foot, double m, double tol, Spec& s, std::vector<std::string>& notes, std::string& why);
// The bridge's solids (closed, valid); false with why when it cannot be made.
bool build(const Spec& s, Made& out, std::string& why);

// Card 74C9, intent op=design: the bridge's parameters the words of a brief say ("跨河的步行桥", "an S-shaped bridge over
// the road with rainbow fins"), as a move's JSON with no spaces (ArchMove Params=); `said` the words heard. The seed picks
// the accent when the words name none (1: an arched white truss, 2: an arched timber box, 3: an S under gradient fins,
// 4: a chain of rings). Command-line safe: no quotes needed, colours by palette name.
std::string paramsFromWords(const std::string& say, int seed, std::vector<std::string>* said = nullptr);
// The words name a footbridge ("步行桥", "footbridge" ...).
bool saysBridge(const std::string& say);

// The palettes `fins.colours` may name (rainbow, sunset, sea, forest, white) as "#rrggbb" lists.
std::vector<std::string> palette(const std::string& name);

// span, deck_rise, parapet_height, support_count (core/arch/ArchFit.h's parts measures); once.
void registerMeasures();

}  // namespace dn::arch::bridge
