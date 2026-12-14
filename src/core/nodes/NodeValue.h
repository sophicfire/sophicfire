// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The values that flow along a node graph's links (docs/commands/nodes.md, 数据): numbers, integers, switches, text,
// points, vectors, planes, geometry and (batch 24 card M) colours. Every input and output holds a flat list of them (Data); one value is a list
// of one. There are no data trees.

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "opennurbs.h"

namespace dn::nodes {

enum class Type { Any, Number, Integer, Boolean, Text, Point, Vector, Plane, Geometry, Colour };

// "Number", "Point" ... (English; the window translates).
const char* typeName(Type t);

struct Value {
    using Geometry = std::shared_ptr<const ON_Geometry>;
    // Batch 24 card M: a colour (ON_Color, with its alpha) is the last kind.
    std::variant<std::monostate, double, long long, bool, std::string, ON_3dPoint, ON_3dVector, ON_Plane, Geometry, ON_Color> v;

    Type type() const;
    bool empty() const { return v.index() == 0; }

    static Value number(double d) { return {d}; }
    static Value integer(long long i) { return {i}; }
    static Value boolean(bool b) { return {b}; }
    static Value text(std::string s) { return {std::move(s)}; }
    static Value point(const ON_3dPoint& p) { return {p}; }
    static Value vector(const ON_3dVector& d) { return {d}; }
    static Value plane(const ON_Plane& p) { return {p}; }
    static Value geometry(Geometry g) { return {std::move(g)}; }
    static Value colour(const ON_Color& c) { return {c}; }

    const double* asNumber() const { return std::get_if<double>(&v); }
    const long long* asInteger() const { return std::get_if<long long>(&v); }
    const bool* asBoolean() const { return std::get_if<bool>(&v); }
    const std::string* asText() const { return std::get_if<std::string>(&v); }
    const ON_3dPoint* asPoint() const { return std::get_if<ON_3dPoint>(&v); }
    const ON_3dVector* asVector() const { return std::get_if<ON_3dVector>(&v); }
    const ON_Plane* asPlane() const { return std::get_if<ON_Plane>(&v); }
    const Geometry* asGeometry() const { return std::get_if<Geometry>(&v); }
    const ON_Color* asColour() const { return std::get_if<ON_Color>(&v); }
};

using Data = std::vector<Value>;

// The value as `to` (Any: unchanged); nothing when it cannot be. Numbers, integers, switches and text convert among
// themselves (text that reads as one); points and vectors into each other; text "x,y,z" (or "x,y") into a point or
// vector; a point into a point object for a geometry input; a curve that is a point object... not: geometry stays.
std::optional<Value> convert(const Value& value, Type to);

// The value written out: as it is typed on the command line (numbers with up to 12 significant digits, points "x,y,z",
// switches "Yes"/"No") and shown on a node. Geometry: a short description ("Curve", "Polysurface" ...).
std::string toText(const Value& value);

// A number read from text (what a person types: "5", "-2.5", "1e3"); nothing when it is not one.
std::optional<double> readNumber(const std::string& text);

// A value typed into an input of any type: a whole number as an integer, another number as a number, the rest as text
// (so "2" and "3" typed into a script node's x and y add up to 5, not "23").
Value readTyped(const std::string& text);
// N-B: what a person types into an input of any type: "x,y,z" (or "x,y") is a point, else as readTyped (Find Similar
// Member's Item "3,3,0").
Value readInput(const std::string& text);
// Card N-G1: a plane as toText writes it, "O(x,y,z) X(x,y,z) Z(x,y,z)" (X may be left out); nothing when it is not one.
// (A point typed into a Plane input is read by convert: the world XY plane there.)
std::optional<ON_Plane> readPlaneText(const std::string& text);
// N-B: several values typed in one line, split at ';' outside brackets: "1;2;3" is three values, "{0;0;4};{0;?;4}" two
// path masks, "{a;b} -> {b;a}" one rule. Blank parts are dropped.
std::vector<std::string> splitValues(const std::string& text);
// Card 77H: as splitValues for a text input, but a text with no ';' to split at is one value kept as written (" " stays a
// space; empty stays empty, no value).
std::vector<std::string> splitTextValues(const std::string& text);

// Batch 24 card M: a colour read from text: "#rgb", "#rrggbb", "#rrggbbaa" (alpha last), "r,g,b" or "r,g,b,a" (0-255),
// or a plain English name (red, green, blue, black, white, grey/gray, yellow, cyan, magenta, orange, purple, pink, brown).
std::optional<ON_Color> readColour(const std::string& text);
// "#rrggbb", or "#rrggbbaa" when its alpha is below 255. Alpha here is opacity (255 opaque); openNURBS keeps
// transparency in ON_Color::Alpha(), so alpha = 255 - Alpha().
std::string colourText(const ON_Color& c);

// The kind of geometry in words ("Curve", "Surface", "Polysurface", "Mesh", "Point", "SubD", "Geometry").
std::string geometryKind(const ON_Geometry& g);

}  // namespace dn::nodes
