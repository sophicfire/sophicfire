// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47A (docs/commands/batch47_tracery.md, docs/commands/tracery.md): the construction step graph, the ground the
// tracery cards (47B-47F) and the rule geometry of batch 48 (arches, mouldings, control lines, a form grammar) build on.
//
// A graph is an ordered list of items in a plane, each named (A, B, a, F1 ...):
//   - roots, free quantities: `number` (a width, a count, a ratio) and `point` (a free point);
//   - steps, each one definite compass-and-straightedge operation on items before it (never on later ones): a number
//     worked out from others (`expr`), dividing a segment, a line through two points, a perpendicular, a bisector, a
//     circle by centre and radius or through three points, the meeting points of circles and lines, a circle tangent to
//     two or three circles, lines or points (Apollonius), mirror, rotate, a rotated array.
// Where an operation has more than one solution (two circles meet twice, up to eight circles touch three circles) the
// step keeps rules, not an index: "near:X" (nearest to point X), "left:L" (left of the directed line L), "out:F"
// (externally tangent to F) ... Rules say what the wanted solution is, so it does not flip as the roots move.
// Products are what the graph draws: an arc on a circle from point P to point Q (the ends referenced by name, no stored
// coordinates), a whole circle, a segment; each with concentric offsets (bar width, mouldings), a rotated array and a
// mirrored copy. They come out as exact rational arcs.
//
// The graph is worked out step by step, in order (no simultaneous constraint solving): every value is determined by the
// steps before it and can be explained. A step that cannot be made (circles that no longer meet) is marked failed with
// why; the steps after it that need it are blocked; both keep their last valid value (the graph's `last`), and so do
// the products that need them. Nothing throws and nothing is made from a failed step.
//
// Our own design and code (no constraint-solver library); plain C++ and openNURBS only.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::json {
struct Value;
}

namespace dn::tracery {

struct Vec2 {
    double x = 0, y = 0;
};

// What an item is worth once worked out, in the graph's plane coordinates.
struct Value {
    enum class Kind { None, Number, Point, Line, Circle };
    Kind kind = Kind::None;
    double number = 0;  // Number
    Vec2 p;             // Point; a point the Line passes through; the Circle's centre
    Vec2 dir;           // Line: its direction (unit)
    double r = 0;       // Circle: radius
    static Value num(double v);
    static Value point(Vec2 p);
    static Value line(Vec2 through, Vec2 dir);  // dir normalized here
    static Value circle(Vec2 c, double r);
};
const char* kindName(Value::Kind k);

// One root or step. `args` are names of earlier items (an array's entries as "F.2") or, where a number is wanted, an
// expression ("R*sin(pi/3)/(1+sin(pi/3))", names of number items allowed). `rules` choose among several solutions.
struct Item {
    std::string name;
    std::string op;
    std::vector<std::string> args;
    std::vector<std::string> rules;
    std::string note;  // why this step (shown with it; optional)
    bool root() const { return op == "number" || op == "point"; }
};

// What the graph draws. kind "arc": on circle `on` from point `from` to point `to`, the way `way` says (ccw, cw, short,
// long); "circle": the whole circle `on`; "segment": from `from` to `to`. `offsets`: expressions, each a copy offset by
// that much (outwards from the arc's centre, to the left of a segment), as a bar or a moulding. `arrayCentre` and
// `arrayCount`: the product (and its offsets) repeated rotated about that point; `mirror`: a mirrored copy across a line.
struct Product {
    std::string name;
    std::string kind = "arc";
    std::string on, from, to;
    std::string way = "ccw";
    std::vector<std::string> offsets;
    bool keepCentre = true;  // with offsets: the centre line itself drawn too
    std::string arrayCentre, arrayCount;
    std::string mirror;
    // Card 48A (docs/commands/arches_mouldings.md): kind "loop": the products named here (earlier ones, in order) joined
    // end to end into one closed curve (a moulding's section). Each piece is turned round where it has to be to meet the
    // one before; the pieces are not drawn on their own. "section: loop a b c".
    std::vector<std::string> parts;
};

struct Graph {
    std::string name;
    ON_Plane plane = ON_xy_plane;
    std::vector<Item> items;
    std::vector<Product> products;
    // The last valid value of every item (and array entry) worked out: kept by a failed or blocked step, used to keep
    // results steady (a tie no rule breaks goes to the solution nearest the last one). Saved with the graph.
    std::map<std::string, Value> last;

    const Item* item(const std::string& name) const;
    Item* item(const std::string& name);
    const Product* product(const std::string& name) const;
    int indexOf(const std::string& name) const;  // -1 when not there
};

// ---- the steps there are (for describing them: form, what it makes, an example line)
struct OpInfo {
    const char* op;
    const char* form;     // "circle C r", "meet A B [rules]"
    const char* makes;    // "circle"
    const char* summary;  // one line
};
const std::vector<OpInfo>& ops();
const OpInfo* opInfo(const std::string& op);

// ---- working the graph out
enum class Status { Ok, Failed, Blocked, Error };
const char* statusName(Status s);

struct ItemResult {
    Status status = Status::Ok;
    std::string why;        // failed / error: why; blocked: which step it waits for
    std::string blockedBy;  // blocked: the failed (or erroneous) step upstream
    Value value;            // ok: the value; otherwise the last valid one (stale), or none
    bool stale = false;
    std::vector<Value> entries;  // array: every entry (entry k is also "name.k")
    std::string choice;          // several solutions: which one was taken and by which rule ("near:A of 2")
    bool ambiguous = false;      // rules left more than one solution: the one nearest the last was taken
    int solutions = 0;           // how many solutions there were before the rules
};

// One curve a product gives: `key` names it in the product ("foil", "foil#2", "foil/o1", "foil#2/o1", "foil~m").
struct ProductCurve {
    std::string key;
    bool isArc = true;  // arc (a whole circle when `full`) or a segment
    bool full = false;
    Vec2 c;
    double r = 0;
    double a0 = 0, sweep = 0;  // arc: start angle and signed sweep (radians, in the plane)
    Vec2 p0, p1;               // segment
    // Card 48A: a loop (isArc false): its pieces end to end, each an arc or a segment as above; p0 = p1 its start.
    std::vector<ProductCurve> parts;
};

struct ProductResult {
    std::string name;
    Status status = Status::Ok;
    std::string why, blockedBy;
    std::vector<ProductCurve> curves;  // ok: the curves; otherwise none (the last valid curves stay where they are)
};

struct Evaluation {
    std::vector<std::pair<std::string, ItemResult>> items;  // in the graph's order
    std::vector<ProductResult> products;
    std::map<std::string, Value> last;  // the graph's `last` updated with every value worked out now
    std::string firstFailure;           // the first step that failed (or was in error), empty when none
    bool ok() const { return firstFailure.empty(); }
    const ItemResult* item(const std::string& name) const;
    const ProductResult* product(const std::string& name) const;
};

// Works the graph out, in order. Uses graph.last for the last valid values.
Evaluation evaluate(const Graph& g);

// Problems found before working anything out: names (unique, letters, digits, _ and '), steps that refer to themselves
// or to later items, unknown operations, wrong numbers of arguments, products referring to unknown items. Empty: none.
std::vector<std::string> validate(const Graph& g);

// ---- editing
// A root's value set: a number ("120") or a point ("10,20" / "10 20"). False with `why` when it is not a root, or the
// text is not a value of its kind.
bool setRoot(Graph& g, const std::string& name, const std::string& value, std::string* why = nullptr);
// Adds or replaces (by name) a step or product written as one line (the text form below). False with `why` when the
// line does not read, or the graph would not validate.
bool putLine(Graph& g, const std::string& line, std::string* why = nullptr);
// Removes an item or product by name; also everything after it that refers to it (named in `removed`).
bool removeNamed(Graph& g, const std::string& name, std::vector<std::string>* removed = nullptr);

// ---- the text form, one line each (also how a graph is shown to people and AI):
//   R = number 100
//   O = point 0 0
//   Outer = circle O R
//   F = tangent Outer M1 M2 in:Outer near:A      # rules after the arguments
//   foil: arc Fs.0 from T2 to T0 long array O 3 offsets -w/2,w/2
// '#' starts a comment (kept as the step's note).
std::string toText(const Graph& g);
std::optional<Graph> fromText(const std::string& text, const std::string& name, std::string* why = nullptr);
std::string itemLine(const Item& it);
std::string productLine(const Product& p);

// ---- JSON (how the graph is kept in the 3dm file)
json::Value toJson(const Graph& g, bool withLast = true);
std::optional<Graph> fromJson(const json::Value& v, std::string* why = nullptr);
// The evaluation as JSON (every item's status, value, choice; every product's curves), for run_code and MCP.
json::Value evaluationJson(const Graph& g, const Evaluation& e);

// ---- output
// The product curves as exact rational NURBS in 3D (on the graph's plane).
ON_NurbsCurve toNurbs(const Graph& g, const ProductCurve& c);

// A drawing of the graph (construction: circles and lines dashed, points named; products solid; failed steps red,
// blocked ones grey) as SVG text, `size` pixels wide.
std::string drawingSvg(const Graph& g, const Evaluation& e, int size = 800, bool construction = true);

// ---- examples (also the tests' graphs)
// "trefoil" (three foils in a circle, r = R·sin(π/3)/(1+sin(π/3))), "foils" (n foils, n a root), "pointed" (an
// equilateral pointed arch). Nothing for an unknown name.
std::optional<Graph> example(const std::string& name);
std::vector<std::string> exampleNames();

// ---- the expression reader used by `expr` and number arguments (numbers, + - * / ^, parentheses, pi, sin cos tan
// asin acos atan atan2 sqrt abs min max pow floor round, dist(P,Q), radius(C), x(P), y(P); trigonometry in radians, and
// deg(x) / rad(x) to convert). `lookup` gives a named item's value. Nothing with `why` when it does not read or a name is
// unknown or not a number.
std::optional<double> evalExpr(const std::string& text, const std::function<std::optional<Value>(const std::string&)>& lookup,
                               std::string* why = nullptr);
// The names an expression refers to (for dependencies and validation).
std::vector<std::string> exprNames(const std::string& text);

}  // namespace dn::tracery
