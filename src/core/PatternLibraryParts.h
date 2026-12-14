// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2: what PatternLibrary.cpp and PatternLibraryGrow.cpp share (inside the core only).

#include <random>
#include <string>
#include <vector>

#include "core/PatternLibrary.h"

namespace dn::patterns::parts {

inline Vec2 v2(double x, double y) { return {x, y}; }
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, double k) { return {a.x * k, a.y * k}; }
inline double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a);
Vec2 unit(Vec2 a);
Vec2 polar(double r, double a);

// A polyline as segments (closed: back to the first point).
void polyline(std::vector<ProductCurve>& out, const std::vector<Vec2>& pts, bool closed = false);
// Each curve moved and scaled: p -> p * k + at.
std::vector<ProductCurve> placed(const std::vector<ProductCurve>& curves, double k, Vec2 at);

// The patterns made straight over the rectangle (not a repeated cell): Penrose, Voronoi, pebbles, cracked ice, maze,
// veins, growth, sunflower, ashlar, shattered triangles, the row-stacked tilings, kagome, weave, overlapping scales.
// True when `id` is one of them (`r` filled, its `why` set when it cannot be made).
bool growPattern(const std::string& id, const PatternSettings& s, double W, double H, PatternResult& r);
// Card 58A: the corners of each cracked-ice pane (for the tests: mostly four and five, few triangles).
std::vector<int> iceCrackCorners(const PatternSettings& s, double W, double H);

}  // namespace dn::patterns::parts
