// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): tiling a grid by adjacency rules, our own
// wave function collapse. Every cell starts able to hold every tile; the cell with the fewest choices left (weighted
// entropy, ties broken by the seed) is given one tile, picked by weight; what that rules out next door is taken out,
// and so on until every cell holds one tile. When a cell is left with nothing (a contradiction) the last choices are
// undone one by one (the tile tried is ruled out there, the rest kept), so a grid that can be tiled is tiled and one
// that cannot is reported with the cell where it ran out. Written from the public descriptions of the method (tiles
// with edge labels, lowest entropy first, constraint propagation); the code and names are ours. No Qt.
//
// Tiles meet along edges. Each tile has a label on each side (east, north, west, south); two cells side by side fit
// when the labels facing each other match: equal, or (reverseMatch) one is the other read backwards (labels written
// corner to corner going round each tile anticlockwise, as for corner-coloured tiles). A label may list several
// alternatives with '|' ("w|p" fits "w" and "p"). A tile can come turned 90, 180 and 270 degrees as well (its labels
// turned with it). The grid's outer edges can be labelled too (the ground under a facade's lowest row), and cells can
// be fixed to a tile beforehand.
//
// Same rules, same seed: the same tiling, bit for bit (no time, no threads, no addresses).

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace dn::wfc {

enum Side { East = 0, North = 1, West = 2, South = 3 };

struct Tile {
    std::string name;
    std::array<std::string, 4> sides;  // east, north, west, south
    double weight = 1;
    bool rotate = false;               // also turned 90, 180, 270 degrees (each turn a variant of its own)
};

struct Rules {
    std::vector<Tile> tiles;
    bool reverseMatch = false;
    std::array<std::string, 4> border;  // the label every cell on that outer edge must show outwards ("": any)
};

// A tile as placed: which tile of the rules and how many quarter turns anticlockwise.
struct Variant {
    int tile = 0;
    int turns = 0;
    std::array<std::string, 4> sides;
    double weight = 1;
};

// The rules' tiles with their turns (a turned copy whose sides equal another's is left out).
std::vector<Variant> variantsOf(const Rules& r);
// Whether label a (on one cell's side) fits label b (on the neighbour's side facing it).
bool labelsFit(const std::string& a, const std::string& b, bool reverseMatch);

struct Fixed {
    int column = 0, row = 0;
    std::string tile;  // a tile's name (any of its turns)
};

struct Settings {
    int columns = 8, rows = 6;
    unsigned seed = 1;
    int maxBacktracks = 20000;  // undone choices before giving up
    std::vector<Fixed> fixed;
};

struct Result {
    bool solved = false;
    std::vector<int> cells;     // columns * rows, row 0 at the bottom; the variant index (-1 where unsolved)
    std::vector<Variant> variants;
    int choices = 0, backtracks = 0;
    int badColumn = -1, badRow = -1;  // where it ran out (not solved)
    std::string report;               // a sentence: solved, or why not and where
};

Result solve(const Rules& r, const Settings& s);

// Built-in tile sets (the node's Rules "facade" and "paving"; the geometry is the node's).
Rules facadeRules();
Rules pavingRules();

}  // namespace dn::wfc
