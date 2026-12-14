// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48C (docs/commands/grammar.md, docs/commands/batch48_rule_geometry.md): a shape grammar, a rule engine that
// rewrites labelled shapes. Our own code; the academic idea of shape grammars is only the inspiration.
//
// A shape is a labelled piece of plane: a polygon, a circle, or a gap (the curved three-sided space three touching
// circles leave). A rule's left side is a label (and a kind) with conditions on the shape (its area, width, depth, a
// random number of its own); its right side is an operation from a fixed vocabulary (cut a polygon in two by the
// ice-ray rules, split it across its oriented box, divide it by ratios, fill a gap with the circle touching its three
// sides, give it a new label) and the labels of what it makes. Rules are data: JSON in data/grammars/ (schema.json is
// the format, checked when read), or JSON an AI or a person writes.
//
// The engine works one application at a time: the next shape is picked by the grammar's order (largest first, oldest
// first, newest first; ties by id), the rule by priority and then by a seeded weighted draw, so the same grammar, seed
// and parameters always give the same result. Every application is kept, in order, as a derivation entry: which
// shape, which rule, and the choices the operation made (a cut's two ends, a circle). Replaying the derivation from the
// axiom gives the same shapes without drawing a random number, so it can be stepped back (undo) and replayed (card
// 47F's construction replay can use the same list). The randomness an operation uses comes from the seed and the
// shape's id only, so it does not depend on the order shapes are worked in.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/TraceryField.h"
#include "core/nodes/Json.h"

namespace dn::grammar {

using tracery::Vec2;
using tracery::ProductCurve;

struct Circle {
    Vec2 c;
    double r = 0;
    bool container = false;  // in a gap: the gap lies inside this circle (it holds the others)
};

struct Shape {
    int id = -1;
    std::string label;
    std::string kind;           // polygon, circle, gap
    std::vector<Vec2> pts;      // polygon: a counter-clockwise ring (the first point not repeated)
    Circle circle;              // circle
    std::vector<Circle> sides;  // gap: its three circles
    std::vector<unsigned char> street;  // polygon: per edge (i to i+1), it faces a street (parcels)
    int parent = -1;
    int depth = 0;
    int madeBy = -1;  // the derivation entry that made it (-1: the axiom)
    bool live = true; // false once a rule has rewritten it
    double area() const;
};

struct Rule {
    std::string name;
    std::string label;               // the left side's label
    std::string kind;                // and kind (empty: any)
    std::vector<std::string> when;   // conditions: "area >= 1.5*target_area", "depth < levels"
    std::string op;                  // the right side's operation
    json::Value params;              // the operation's parameters (numbers, expressions, arrays of them)
    std::vector<std::string> out;    // the labels of what it makes
    double weight = 1;
    int priority = 0;
    std::string note;
};

struct Param {
    std::string name;
    std::string value;  // an expression (may use earlier parameters)
    std::string what;
};

struct Grammar {
    std::string id, name, nameZh, summary, summaryZh;
    std::vector<Param> params;
    json::Value axiom;            // an array of shape specs
    std::vector<Rule> rules;
    std::string order = "largest";  // largest, oldest, newest
    json::Value output;           // {lines, bars, frame, layers}
    json::Value source;           // the JSON it was read from
    const Rule* rule(const std::string& name) const;
};

// ---- the operations (the right sides there are)
struct OpInfo {
    const char* name;
    const char* takes;    // polygon, gap, any
    int outs;             // labels it needs (-1: any number, at least one)
    const char* params;   // the parameters it reads, comma separated
    const char* summary;
};
const std::vector<OpInfo>& ops();
const OpInfo* opInfo(const std::string& name);

// ---- reading and checking
// Problems with a grammar's JSON (unknown keys, missing fields, unknown operations, labels counts, conditions that do
// not read, names an expression uses that are not there). Empty: none.
std::vector<std::string> validateGrammar(const json::Value& j);
std::optional<Grammar> grammarFromJson(const json::Value& j, std::string* why = nullptr);
// The grammars in data/grammars/ (built in), in a fixed order; one found by id, name or Chinese name.
const std::vector<Grammar>& library();
const Grammar* findGrammar(const std::string& name);
// The library's files that did not pass the check (for the tests): file name and its problems.
std::vector<std::pair<std::string, std::vector<std::string>>> libraryProblems();

// ---- a derivation
struct Application {
    std::string rule;
    int shape = -1;
    std::string label;          // the shape's label then
    json::Value chosen;         // what the operation chose (replayed as it is)
    std::vector<int> made;      // the shapes it made
    std::vector<ProductCurve> lines;  // lines it drew (cuts, circles)
};

struct State {
    Grammar g;
    long long seed = 1;
    std::map<std::string, std::string> overrides;      // parameters given (name: expression)
    std::vector<std::pair<std::string, double>> values;  // every parameter worked out
    std::vector<Shape> shapes;                          // every shape ever made; shapes[i].id == i
    std::vector<Application> derivation;
    std::vector<ProductCurve> axiomLines;               // the axiom's outlines and circles
    std::vector<int> stuck;                             // shapes no rule could rewrite (not kept: found again)
    double eps = 1e-9;
    std::vector<std::pair<Vec2, Vec2>> streets;         // street edges (parcels)
    std::optional<double> value(const std::string& name) const;
    int liveCount() const;
};

// The axiom laid out: nothing (and `why`) when the parameters or the axiom do not work out.
std::optional<State> begin(const Grammar& g, const std::map<std::string, std::string>& overrides, long long seed, std::string* why = nullptr);

struct StepResult {
    bool applied = false;
    bool done = false;  // no rule applies to any shape any more
    int index = -1;     // the derivation entry made
    std::string why;
};
// One application. `rule`: only that rule; `shape`: only that shape (else the next by the grammar's order).
StepResult step(State& s, const std::string& rule = {}, int shape = -1);
// Up to `count` applications (0: until no rule applies, at most `cap`). The number made.
int run(State& s, int count, int cap = 5000, std::string* why = nullptr);
// The last `count` applications taken back (the derivation replayed without them).
bool undo(State& s, int count, std::string* why = nullptr);
// The derivation replayed from the axiom with the choices it records (no random draws): the same shapes, or false
// with `why` where an entry does not apply any more.
std::optional<State> replay(const Grammar& g, const std::map<std::string, std::string>& overrides, long long seed,
                            const std::vector<Application>& derivation, std::string* why = nullptr);
// Whether two states have the same shapes (labels, kinds, geometry within `tol`).
bool sameShapes(const State& a, const State& b, double tol, std::string* why = nullptr);

// ---- reading a derivation
std::vector<const Shape*> leaves(const State& s);              // live shapes
std::vector<ProductCurve> skeleton(const State& s);            // the axiom's lines and every application's
std::vector<ProductCurve> cutLines(const State& s);            // the applications' lines only
std::string derivationText(const State& s, int last = -1);     // one line each (the last `last`, -1: all)

// The bars round the leaves: the skeleton's lines `bar` wide; with `frame` > 0 the axiom's polygon outline is a frame
// that wide (card 47D's Frame cut), every cut line joining it. Card 47C/47D's trimmed bars, exact lines and arcs.
tracery::CutResult bars(const State& s, double bar, double frame, int layers = 1);

// A drawing: the bars filled (when given), else the leaves outlined, each leaf's label small at its centre when
// `labels`; `size` pixels wide.
std::string drawingSvg(const State& s, const tracery::CutResult* bars, int size = 800, bool labels = false);

// ---- JSON (what the document keeps, and run_code)
json::Value applicationJson(const Application& a);
std::optional<Application> applicationFromJson(const json::Value& v, std::string* why = nullptr);
json::Value grammarJson(const Grammar& g);  // the source JSON
json::Value stateJson(const State& s, bool shapes = true);
// A state from its JSON: the grammar (embedded or from the library), the parameters and seed, the derivation replayed.
std::optional<State> stateFromJson(const json::Value& v, std::string* why = nullptr);

// ---- comparison helpers for the re-expressed recursions (card 48C's test of generality)
// The fill (47C's motif "fill" in a circle frame) as an axiom: a rim, n foils, a core and the 2n gaps between them.
// The grammar "tangent-fill" does this from data; this gives the expected sizes.
double foilRadius(double R, int n);

}  // namespace dn::grammar
