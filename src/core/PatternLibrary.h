// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 9 and the 2026-11-29 note): the pattern library.
// About fifty common patterns and tilings written as our own construction steps: frets and scrolls, waves and scales,
// weaves, grids, the Archimedean, 2-uniform and pentagon tilings, star lattices, Penrose rhombs, deformed (Escher-like)
// tiles, the seventeen wallpaper groups with a motif, mazes, veins and growth, Voronoi, pebbles and cracked ice. Each is
// traditional or general geometry from public geometric rules, drawn our own way; each carries its rule in words (the
// construction steps, as batch 47 writes them), so the rule can be read, checked and changed.
//
// The patterns are centre lines in a plane (exact arcs and segments, the batch 47 tracery form: tracery.cut makes bars
// from them, tracery.solid grows them, tracery.map bends them onto a surface), laid over a rectangle `width` by `height`
// with its lower-left corner at the origin. A repeating pattern is a cell repeated over its lattice; the cell is sized
// so a whole number of repeats spans the width (a band closes on itself round a bangle or a column).
//
// Plain C++ and openNURBS (through the tracery types); no Qt.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/TraceryField.h"

namespace dn::patterns {

using tracery::ProductCurve;
using tracery::Vec2;

struct PatternInfo {
    std::string id;      // "key", "wallpaper.p4m" ...
    std::string name;    // English
    std::string nameZh;  // Chinese
    std::string family;  // band, grid, star, tiling, uniform, pentagon, aperiodic, deformed, wallpaper, growth, random, custom
    std::string rule;    // the construction, step by step (English)
    std::string ruleZh;  // the same in Chinese
    bool band = false;   // reads as a band (one row high when no height is given)
    bool seeded = false; // Seed changes it
};

// Every pattern, in the library's order.
const std::vector<PatternInfo>& library();
// By id, English or Chinese name (any case); null when none.
const PatternInfo* findPattern(const std::string& text);
// The families in order and the ids of the wallpaper groups (p1 ... p6m).
const std::vector<std::string>& wallpaperGroups();

struct PatternSettings {
    double cell = 10;     // one repeat across (a band's module, a tile's edge, a maze's corridor)
    double width = 0;     // the rectangle (0: eight repeats for a band, six otherwise)
    double height = 0;    // (0: one row for a band, six repeats otherwise)
    int seed = 1;         // seeded patterns
    double shape = 0.5;   // a pattern's own shape value, 0..1 (a scroll's turns, a wave's height, a deformation's bulge)
    std::string rule;     // custom: how the motif is repeated (a wallpaper group, rotation:N, brick, halfdrop)
    std::vector<ProductCurve> motif;  // custom and wallpaper: the motif (else our own small hook)
};

struct PatternResult {
    std::vector<ProductCurve> lines;                       // the centre lines, merged where copies share them
    std::vector<std::unique_ptr<ON_NurbsCurve>> smooth;    // closed smooth curves (pebbles), in plane coordinates (z 0)
    double width = 0, height = 0;                          // the rectangle used
    double cell = 0;                                       // the repeat as fitted (0: not a repeat)
    int across = 0, up = 0;                                // repeats across and up (0: not a repeat)
    std::string why;
    bool ok() const { return why.empty() && (!lines.empty() || !smooth.empty()); }
};

// The pattern `id` over its rectangle.
PatternResult makePattern(const std::string& id, const PatternSettings& s);

// The curves on `plane` (exact arcs and lines), joined end to end where they meet; and closed regions between them
// (tiles, cells, openings: the faces the lines enclose inside the rectangle) when there are not too many.
std::vector<std::unique_ptr<ON_Curve>> toCurves(const PatternResult& r, const ON_Plane& plane, double tol, bool join = true);
std::vector<std::unique_ptr<ON_Curve>> tileCurves(const PatternResult& r, const ON_Plane& plane, int most = 3000);

// ---- pieces the library is built from (exposed for the tests)
ProductCurve segment(Vec2 a, Vec2 b);
ProductCurve arc(Vec2 c, double r, double a0, double sweep);  // radians, sweep signed
// The curves inside [x0, x1] x [y0, y1] (cut where they cross; lines along the edge kept).
std::vector<ProductCurve> clipToRect(const std::vector<ProductCurve>& curves, double x0, double y0, double x1, double y1);
// A two-centre spiral (half turns of shrinking radius, exact arcs): from the point at angle `a0` on the circle (c, r),
// turning `dir` (+1 counter-clockwise), each half turn `step` smaller, `halfTurns` of them.
std::vector<ProductCurve> spiral(Vec2 c, double r, double a0, int dir, double step, int halfTurns);
// The parts of `curves` outside every shape that is in front of them: shape k hides curves of owner < k (`inside`
// says whether a point is inside shape k). Curves are cut where they cross.
std::vector<ProductCurve> occlude(const std::vector<std::pair<ProductCurve, int>>& curves, int shapes,
                                  const std::function<bool(int shape, Vec2 p)>& inside);

}  // namespace dn::patterns
