// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47C (docs/commands/batch47_tracery.md, docs/commands/tracery.md section 14): tracery motifs. Each motif is a
// block of 47A construction steps (core/Tracery.h), written out as step text with its parameters as roots, so it can be
// expanded and edited step by step like any graph:
//   - foils: a ring of n foils (3 to 8) in a circle, r = R·sin(π/n)/(1+sin(π/n)); cusps off: the foils are whole
//     circles; cusps on: one foiled opening whose lobes meet in sharp cusps (the eyes touch);
//   - petals: n semicircles from the centre to the rim, all turning the same way (a rotating petal rosette);
//   - mouchettes: fish bladders: two counter-rotating (n = 2) or a rotating ring of three or more round a hub; cusps on:
//     three lobes meeting in sharp cusps in each one's round head (where the heads are apart and big enough);
//   - star / polygon: an inscribed star {n/2} (pentagram, hexagram) or polygon {n/1} (triangle, square ...);
//   - fill: n foils, then the gaps filled with tangent circles, each new gap again by the same rule (levels deep);
//   - none: the frame alone.
// The motif sits in a field circle (O, R, Outer): the frame circle itself; the circle inscribed in a rectangle; or in a
// pointed arch (equilateral, lancet, drop) the oculus over its two lights (lancets), or the circle in its head.
//
// The spec's every value is a number root of the graph (frame, motif, n, S, w ...), so the graph alone says what it
// is: specOf(graph) reads it back. Structure (which steps there are) depends only on structureKey(spec): a change of
// another value is a setRoot; a change of the structure writes the steps again.

#include <optional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn::tracery {

struct MotifSpec {
    std::string frame = "circle";        // circle, arch, rectangle
    std::string motif = "foils";         // foils, petals, mouchettes, star, polygon, fill, none
    int count = 4;                       // symmetry count n
    double size = 100;                   // the circle's radius; the arch's span; the rectangle's width
    double height = 0;                   // rectangle: its height (0: square)
    double jambs = 60;                   // arch: the straight jambs below the springing line (0: none, a base line)
    std::string arch = "equilateral";    // equilateral, lancet, drop
    int lights = 2;                      // arch: 2 lights (lancets) with an oculus over them, or 0 (a circle in the head)
    double bar = 6;                      // bar width
    int layers = 1;                      // moulding layers (stepped)
    bool cusps = false;                  // foils: one cusped opening, or separate round foils; mouchettes: cusped heads
    double depth = 0;                    // extrusion depth (0: flat)
    int levels = 2;                      // fill: how many times the gaps are filled
    double hub = 0.25;                   // petals, mouchettes: the hub's radius as a part of R (0: none; an S curve for n = 2)
};

// The words the spec takes (for the command's options and run_code).
const std::vector<std::string>& frameNames();   // circle, arch, rectangle
const std::vector<std::string>& motifNames();   // foils, petals, mouchettes, star, polygon, fill, none
const std::vector<std::string>& archNames();    // equilateral, lancet, drop
double archRatio(const std::string& arch);      // the arcs' radius as a part of the span: 1, 1.5, 0.75

// Problems with a spec (unknown words, counts or sizes out of range). Empty: none.
std::vector<std::string> checkSpec(const MotifSpec& s);
// What decides the steps: changes of anything else are only new root values.
std::string structureKey(const MotifSpec& s);

// The motif's graph: roots (every spec value), steps, skeleton products (the bars' centre lines) and construction
// products (named c_..., drawn on the construction layer). Nothing (and `why`) when the spec is not usable.
std::optional<Graph> motifGraph(const MotifSpec& s, const std::string& name, std::string* why = nullptr);
std::string motifText(const MotifSpec& s);  // the same as step text

// The spec a graph's roots say (a graph made by motifGraph, maybe edited since). Nothing when it has no `motif` root.
std::optional<MotifSpec> specOf(const Graph& g);
// The roots a spec sets, as name and value (for setRoot): every spec value.
std::vector<std::pair<std::string, double>> specRoots(const MotifSpec& s);
// The spec's values by the names the history record and run_code use ("count", "size", "bar" ...), and back.
std::vector<std::pair<std::string, double>> specValues(const MotifSpec& s);
bool setSpecValue(MotifSpec& s, const std::string& key, double v);

// Whether a product is construction (drawn on the construction layer, not a bar's centre line).
bool isConstruction(const std::string& productName);

// ---- examples, redrawn by rule: circles6 (six circles of R/3 in a ring), rosette (rotating petals), window (a pointed
// arch of two lancets with a cusped foil over them), mouchettes2 (two counter-rotating fish bladders), whirl3 (three
// rotating fish bladders), star5, fill.
std::vector<std::string> motifExampleNames();
std::optional<MotifSpec> motifExample(const std::string& name);
std::string motifExampleNote(const std::string& name);

}  // namespace dn::tracery
