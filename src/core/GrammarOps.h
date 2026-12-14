// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48C: the operations a grammar rule's right side names (core/Grammar.h), for Grammar.cpp and GrammarOps.cpp.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Grammar.h"

namespace dn::grammar::detail {

// splitmix64 over a few integers: a number in [0, 1) the same on every machine.
std::uint64_t mix(std::uint64_t a, std::uint64_t b = 0, std::uint64_t c = 0);
double unit01(std::uint64_t h);
std::uint64_t textHash(const std::string& s);

struct Rng {
    std::uint64_t state;
    explicit Rng(std::uint64_t s) : state(s) {}
    double next();                      // [0, 1)
    double range(double lo, double hi);
};

struct OpCall {
    const State& state;
    const Rule& rule;
    const Shape& shape;
    // A parameter of the rule as a number (expressions over the grammar's parameters and the shape's attributes), or
    // `fallback` when the rule does not give it; false with `why` when it does not work out.
    std::function<std::optional<double>(const std::string& key, double fallback)> num;
    std::function<std::vector<double>(const std::string& key, std::vector<double> fallback)> nums;
    const json::Value* replay = nullptr;  // replaying: what was chosen then
};

struct OpOut {
    std::vector<Shape> made;  // ids, parents and depths are set by the engine; labels by `out` (when left empty)
    std::vector<ProductCurve> lines;
    json::Value chosen = json::Value::object();
    std::string why;
};

using OpFn = bool (*)(const OpCall& c, OpOut& o);
OpFn opFunction(const std::string& name);

// ---- plane helpers
double ringArea(const std::vector<Vec2>& r);  // signed
Vec2 ringCentroid(const std::vector<Vec2>& r);
double ringWidth(const std::vector<Vec2>& r);   // the least distance across (convex: exact; else of its hull)
double ringLength(const std::vector<Vec2>& r);  // the oriented box's long side
double ringPerimeter(const std::vector<Vec2>& r);
bool pointInRing(const std::vector<Vec2>& r, Vec2 p);
double gapArea(const std::vector<Circle>& sides);
Vec2 touchPoint(const Circle& a, const Circle& b);
ProductCurve segmentCurve(Vec2 a, Vec2 b, const std::string& key);
ProductCurve circleCurve(Vec2 c, double r, const std::string& key);

}  // namespace dn::grammar::detail
