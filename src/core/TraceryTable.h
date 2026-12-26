// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Tracery panel's data (docs/commands/tracery.md section 19; the user, 2026-12-24: tracery needs a panel, typed lines
// alone are not enough): what tracery there is in a document (designs, plain step graphs, patterns, solids), and one
// graph as a table a person reads: its roots with what a control needs (a number with a slider's ends, a whole number,
// a choice read from the root's own note "0 circle, 1 pointed arch, 2 rectangle", a point), its steps with their state
// and the reason a step failed, its products. Nothing here draws or changes a document: the panel (TraceryPanel) and
// the tests read it.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::tracery {

// One thing the panel lists.
struct Entry {
    std::string kind;     // design, graph, pattern, solid
    std::string name;
    std::string of;       // a pattern's cell; a solid's source
    std::string graph;    // the step graph it is made by (a design or graph: itself; a pattern: its cell; a solid: its source's)
    ObjectId object = 0;  // what is selected for it: the bars, a graph's first curve, the pattern's bars, the solid
};
// Designs, then graphs that are not designs, then patterns, then solids, each in the document's order.
std::vector<Entry> entries(const Document& doc);
// The entry an object belongs to (its name; empty when none), by kind first: a solid, a pattern, a design, a graph.
std::string entryOf(const Document& doc, ObjectId id);

struct RootRow {
    std::string name, note;
    enum class Kind { Number, Whole, Choice, Point } kind = Kind::Number;
    double value = 0;  // Number, Whole, Choice
    Vec2 point;        // Point
    double lo = 0, hi = 1;  // the slider's ends (Number, Whole)
    int decimals = 2;
    std::vector<std::pair<int, std::string>> choices;  // Choice: value and words
    std::string text;  // the value as typed ("120", "10 20")
};
struct StepRow {
    int index = -1;  // in graph.items
    std::string name, op, text;  // text: the step's line after "name = "
    std::string makes;           // number, point, line, circle
    std::string value;           // what it is worth now, in words
    std::string note, why, blockedBy, choice;
    Status status = Status::Ok;
    bool ambiguous = false, stale = false;
};
struct ProductRow {
    int index = -1;  // in graph.products
    std::string name, text, why, blockedBy;
    Status status = Status::Ok;
    int curves = 0;
};
struct Table {
    std::vector<RootRow> roots;
    std::vector<StepRow> steps;
    std::vector<ProductRow> products;
    int failed = 0, blocked = 0, ambiguous = 0;
    std::string summary;  // "25 steps, 3 products: all worked out" / "... : 1 failed (F), 2 waiting for it"
};
Table tableOf(const Graph& g, const Evaluation& e);

// ---- batch 3 (section 19.3): an entry deleted.
// What is made from an entry and goes when it is deleted: the patterns of a design or graph, the solids of those and of
// it; a pattern's solids. In the list's order.
std::vector<std::string> madeFrom(const Document& doc, const std::string& name);
// The entry deleted with all it has in the model (a design's or graph's curves and bars, a pattern's objects, a solid)
// and what is made from it, in one undo step `step` (or the open one). False when there is no such entry.
bool deleteEntry(Document& doc, const std::string& name, const std::string& step);

// ---- batch 2 (section 19.2): steps added, changed and removed in the panel, table and views linked both ways.

// One way of writing a step or a product, as a form to fill in: "circle C RADIUS" and "circle C P" are two.
struct Slot {
    std::string name;  // as the form writes it: C, RADIUS, P
    bool item = true;  // a point, line or circle named (it can be clicked in a view); else a number or an expression
    bool optional = false;
};
struct OpForm {
    std::string op;    // circle, tangent ...; a product: arc, circle, segment
    std::string form;  // "circle C RADIUS"; a product: "draw arc CIRCLE from P to Q"
    std::string makes, summary;
    std::vector<Slot> fields;
    bool rules = false;    // rules may follow its arguments (near:X, in:F, small ...)
    bool product = false;  // a product: what the graph draws; options may follow (long, array O n, offsets -w/2,w/2, mirror L)
};
// Every form: the steps' (core/Tracery ops(), one for each way an operation is written), then the three products'.
const std::vector<OpForm>& opForms();
// The line a filled form makes: "F = tangent Outer M1 M2 in:Outer  # note", a product "foil: arc F from A to B long".
// `extra`: a step's rules, a product's options. Empty optional slots at the end are left out.
std::string composeLine(const OpForm& f, const std::string& name, const std::vector<std::string>& values, const std::string& extra,
                        const std::string& note);
// A step of the graph taken apart for its form: the form's index in opForms() with the slots' values and the rules;
// -1 when none fits (a product, or a step written another way: it is edited as text).
int formOf(const Graph& g, const Evaluation& e, const std::string& name, std::vector<std::string>& values, std::string& rules);
// A step's or product's line without its name and note: "tangent Outer M1 M2 in:Outer", "arc F from A to B long".
std::string stepText(const Graph& g, const std::string& name);
// What a step or product is built on: the items it names (an array's entry as "Fs.2"), in the order written.
std::vector<std::string> inputsOf(const Graph& g, const std::string& name);
// What goes with a step when it is removed: every later step and product built on it, in order (itself not among them).
std::vector<std::string> dependents(const Graph& g, const std::string& name);
// A name no item or product has, by what the step makes: P1 (point), L1 (line), C1 (circle), v1 (number), d1 (a product).
std::string freeStepName(const Graph& g, const std::string& makes, bool product);
// "Fs.2" -> "Fs": the item an entry belongs to.
std::string baseName(const std::string& name);

// How far the construction reaches (lines are drawn and clicked across it): the middle and a radius round everything
// worked out.
struct Extent {
    Vec2 mid;
    double reach = 1;
};
Extent extentOf(const Evaluation& e);
// The construction item under a place in a view: `toScreen` puts a point of the graph's plane on the screen (false:
// not seen), x and y the place, tol how near in pixels. A point wins over a line or circle as near. An array's entry
// comes back as "Fs.2". Empty: nothing there.
std::string hitItem(const Evaluation& e, const std::function<bool(Vec2, double&, double&)>& toScreen, double x, double y, double tol);

// A value in words: "100", "(0, 0)", "circle at (0, 0), radius 100", "line through (0, 0) at 90 deg".
std::string valueText(const Value& v);
// A number as the panel shows and types it: at most six significant digits, no trailing zeros.
std::string shortNumber(double v);
// A root's note read as choices ("0 circle, 1 pointed arch, 2 rectangle"): empty when it is not such a list.
std::vector<std::pair<int, std::string>> noteChoices(const std::string& note);

}  // namespace dn::tracery
