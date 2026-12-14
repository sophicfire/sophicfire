// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48D (docs/commands/proportions.md section 10, docs/commands/batch48_rule_geometry.md): dynamic symmetry, root
// rectangles and their armatures, after the user's own tool (Dong_Symmetry), re-written in our own code.
//
// A root rectangle (phi, root phi, root 2 ... root 9, 3:2, 5:4, 4:3, 1:1 or any ratio) carries an armature: basic
// diagonals, MAD, stacked halves, rebated squares, overlapping, overlapping + MAD, theme of N, reciprocals, whirling
// squares (with quarter arcs), side by side (data/proportion_systems/dynamic.json). Everything is generated and named:
//   - lines: the frame's sides (bottom, top, left, right), grid lines (v_1_4, h_3_8), diagonals (LL_UR, UL_LR), fans from
//     a corner to a division of a far side (LL_top_1_4: from the lower left corner to a quarter along the top), the
//     reciprocals (recip_UL: from the upper left corner perpendicular to the diagonal LL_UR), rebates (rebate_L),
//     squares' diagonals (sqL_d1), whirling squares' cuts (wcut1) and arcs (warc1) ...;
//   - points: corners (LL, LR, UR, UL), divisions of the sides (top_1_4: reduced fractions, so a half is top_1_2 whoever
//     drew it), the eyes (eye_UR: where the reciprocal from the corner across meets the diagonal, the pole the
//     reciprocals whirl round, lying toward that corner), the centre, every crossing of two lines (x_A__B, also "A&B"),
//     each sub-rectangle's centre and eyes (square_R.eye_UL);
//   - sub-rectangles: frame, grid cells (cell_2_3: column 2, row 3), rebated squares (square_L, square_R), what is left
//     beside them (rest_L, rest_R), their overlap, the whirling squares (wsq1 ...) and what is left (wrest1 ...), halves,
//     the reciprocal rectangles at the ends (reciprocal_L).
// Any of them can be picked (Pick=, names, globs, groups, "-" to leave out) as control lines and snap points; the rest
// stay faint or are left out. One side, one corner, a crop (Crop=left or fractions) are as easy as the whole.
//
// Exact: the armature is a 47A construction step graph (core/Tracery.h): roots r (the ratio), W and H; every point and
// line one compass-and-straightedge step (divide, perp, meet, circle); the whirling squares cut by compass (a circle
// about a corner through the next, met with the side), their arcs exact rational arcs; a picked crossing a `meet` of its
// two lines. Changing r or W (TraceryGraph set) works everything out again.
//
// Reverse: analyze() reads a layout (core/Proportion.h) against the armatures on its outline: which named points its
// key points and parts' centres sit on, which lines its parts' edges and corners lie on, and how many such hits random
// layouts of the same parts get (so a hit that chance gives is said to be one). No symmetry is asked for.
//
// Compose: where a named point lies in a frame (fractions from the lower left), for framing a picture (the MCP
// set_camera / screenshot compose= option) and laying out a sheet. Plain C++ and openNURBS, no Qt.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Proportion.h"
#include "core/Tracery.h"

namespace dn::proportion::dynamic {

using Vec2 = tracery::Vec2;

// ---------------------------------------------------------------- the data (dynamic.json)

struct Root {
    std::string id, name, what;
    double value = 1;  // long over short
    std::vector<std::string> aliases;
};
struct ArmatureInfo {
    std::string id, name, nameZh, what;
    std::vector<std::string> params;  // increment, mad, n, eye
};
const std::vector<Root>& roots();
const std::vector<ArmatureInfo>& armatures();
// By id, name or alias (any case); a number ("1.618") or a ratio ("7:5") is a custom root (its id "custom").
std::optional<Root> findRoot(const std::string& name);
// By id, name or Chinese name (any case; "-", " " and "_" alike: "side-by-side", "Rebated squares").
const ArmatureInfo* findArmature(const std::string& name);

// ---------------------------------------------------------------- what to build

struct Spec {
    std::string root = "phi";       // findRoot
    double ratio = 0;               // long over short; set by resolve (custom: given here)
    bool portrait = false;          // the long side upright
    double width = 0, height = 0;   // the frame; one of them 0: from the ratio; both: the frame's own ratio (root custom
                                    // unless it is within 0.1% of a root)
    std::string armature = "basic";
    int increment = 1, mad = 4, n = 4;
    std::string eye = "UR";         // whirling: the eye the squares whirl round
    std::string crop;               // "", left, right, top, bottom, lower-left ..., or "x0,y0,x1,y1" (fractions of the frame)
    std::string pick;               // what to pick (see pick terms below)
    std::string show = "all";       // all: what is not picked drawn faint; picked: only the picked (and the frame)
    bool grid = true;               // the armature's grid lines
};
// Fills ratio, width and height (width 1000 when neither is given); false with why.
bool resolve(Spec& s, std::string& why);

// ---------------------------------------------------------------- what is built

struct Line {
    std::string name, group;  // group: frame, grid, diagonal, reciprocal, fan, half, rebate, square, overlap, whirl, crop
    std::string from, to;     // point names (graph names)
    std::string item;         // the graph's line item for it (meet steps use it)
    Vec2 a, b;
    int weight = 1;           // 0 grid (faint), 1 armature, 2 strong (a rebate, a half, a whirl's cut)
    bool extra = false;       // not part of this armature (the reciprocals outside Basic): drawn and crossed only when picked
};
struct Arc {
    std::string name, group, centre, from, to;
    Vec2 c;
    double r = 0, a0 = 0, sweep = 0;  // radians, signed
};
struct Point {
    std::string name;   // as picked: "eye_UR", "x_LL_UR__v_1_2", "square_R.eye_UL"
    std::string graph;  // its graph item name ('.' as '_')
    std::string kind;   // corner, side, measured, eye, centre, crossing, derived
    Vec2 p;
    std::vector<std::string> lines;  // the lines through it
    std::vector<std::string> aliases;
    std::string step;   // its construction ("meet l_LL_UR lp_LR"); empty until needed for a crossing
};
struct SubRect {
    std::string name, group;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::string left, right, bottom, top;  // the graph's line items bounding it
};

struct Set {
    Spec spec;
    std::string rootName;  // "φ", "√5", "custom 1.4"
    double W = 0, H = 0;
    std::vector<Line> lines;
    std::vector<Arc> arcs;
    std::vector<Point> points;
    std::vector<SubRect> rects;
    std::vector<std::string> picked;      // element names picked (lines, arcs, points, rects), in the order found
    std::vector<std::string> pickNotes;   // pick terms that found nothing, and why
    std::vector<std::string> notes;       // honest remarks (the whirl does not close for this root ...)
    tracery::Graph graph;
    std::map<std::string, std::string> role;  // product name -> frame, picked, faint, grid, mark
    double cx0 = 0, cy0 = 0, cx1 = 1, cy1 = 1;  // the crop (fractions)
    std::map<std::string, std::string> lineAliases;  // another name a line was asked for by -> its name (one line, two ways)

    const Line* line(const std::string& name) const;
    const Arc* arc(const std::string& name) const;
    const Point* point(const std::string& name) const;  // by name or alias, or "A&B"
    const SubRect* rect(const std::string& name) const;
    bool isPicked(const std::string& name) const;
};

// The armature on the frame, everything named, the picks resolved and the step graph written (named `graphName`; its
// plane is the xy plane: the caller places it). Nothing with why when the spec does not resolve.
std::optional<Set> build(Spec spec, const std::string& graphName, std::string* why = nullptr);

// Pick terms (comma separated; a later "-term" leaves out what it finds):
//   a name (a line, arc, point or rectangle; aliases too): LL_UR, eye_UR, square_R, square_R.eye_UL, wcut2
//   A&B: where lines A and B cross;  a glob with *: LL_top_*, *_d1, wsq*
//   a group: frame, grid, diagonals, reciprocals, fans, halves, rebates, squares, whirl, arcs, spiral, eyes, centre,
//            crossings, rects, all
//   corner:LL (the lines from that corner), side:left (the elements in the left half; right, top, bottom too),
//   rect:square_R (the rectangle's outline, its diagonals and its eyes)
// What each term found is in Set.picked; terms that found nothing are in pickNotes.

// The set's elements as JSON: {root, ratio, armature, width, height, lines[{name, group, from, to, a, b}], arcs, points
// [{name, kind, x, y, u, v, lines, aliases, where}], rects[{name, group, x0, y0, x1, y1, ratio}], picked, notes, counts};
// `all`: every crossing (else the first 200 and the count).
json::Value setJson(const Set& s, bool all = false);
// A point's place in words: "left of centre, above it (0.28 across, 0.72 up)".
std::string whereWords(const Set& s, const Vec2& p);

// ---------------------------------------------------------------- drawing

// The armature in the user's diagram grammar: white ground, the frame black, the armature's lines thin dark grey (faint
// when something is picked), the picked lines and arcs red, picked points as red rings with their names; no dashes.
DiagramSheet sheet(const Set& s, const std::string& title = {}, const std::string& caption = {});

// ---------------------------------------------------------------- into the document

// The graph put into the document on Proportions::dynamic (one undo step when none is open): the frame ink, picked red,
// the rest faint grey (Show=picked: not there), picked points as small circles (snap to their centres). The graph name
// made unique. The objects added.
std::vector<ObjectId> addSet(Document& doc, Set& s, const ON_Plane& plane, std::string* name = nullptr);

// ---------------------------------------------------------------- reverse: what a design uses

struct AnalyzeOptions {
    std::vector<std::string> armatures;  // empty: all ten (each with its defaults)
    std::string root = "auto";           // auto: the outline's own ratio (the nearest root named, with its error)
    int increment = 1, mad = 4, n = 4;
    std::string eye;                     // whirling: empty tries the four eyes and keeps the best
    double tolerance = 0.005;            // a hit: within this share of the outline's diagonal
    int trials = 200;
    unsigned seed = 4804;
};
struct Hit {
    std::string what;    // "point entrance", "centre of W1 #2", "left edge of W1 #2", "corner LL of B1"
    std::string kind;    // point (on a named point), line (on a line), edge (an edge along a line)
    std::string element; // the armature's point or line
    std::string text;    // "point entrance is on eye_LL of the phi whirling squares, left of centre, below it"
    double error = 0;    // distance over the outline's diagonal
    Vec2 at;             // where (layout coordinates)
};
struct ArmatureResult {
    std::string armature, name;
    std::string eye;             // whirling: the eye tried
    std::vector<Hit> hits;       // best first
    double score = 0;            // points count 1, edges 0.5, lines 0.25
    double randomMean = 0, randomP90 = 0;
    std::string verdict;         // "no better than chance", "a little above chance", "well beyond chance"
    std::optional<Set> set;
};
struct Analysis {
    bool ok = false;
    std::string why;
    std::string root;            // the root name used
    double ratio = 0, rootError = 0;  // the outline's ratio, and its error from the nearest root
    std::vector<ArmatureResult> armatures;  // best first (by score over the random p90)
    std::vector<std::string> notes;
    Layout layout;
};
Analysis analyze(const Layout& layout, const AnalyzeOptions& o = {});
std::string reportText(const Analysis& a, int maxHits = 8);
json::Value analysisJson(const Analysis& a);
// The best armature drawn with the layout: the layout black, the armature faint, the hits red.
DiagramSheet analysisSheet(const Analysis& a, const std::string& title = {});

// ---------------------------------------------------------------- compose (framing a picture, a sheet)

struct Composition {
    bool ok = false;
    std::string why;
    std::string point;    // the point's name
    double u = 0.5, v = 0.5;  // its place in the root rectangle, from the lower left (0..1)
    // the root rectangle fitted in a picture of this size (pixels, y down): its box, and the point in pixels
    double px = 0, py = 0, frameX = 0, frameY = 0, frameW = 0, frameH = 0;
};
// The named point (or "u,v" fractions) of an armature on a root rectangle fitted, centred, in a picture `width` x
// `height` (root "auto" or empty: the picture's own ratio, the whole picture is the frame).
Composition compose(const std::string& root, const std::string& armature, const std::string& at, double width, double height,
                    const std::string& eye = "UR");

// ---------------------------------------------------------------- run_code (dn.proportions.dynamic / armatures / compose)

// The spec from script words: {root, armature, width, height, portrait, increment, mad, n, eye, crop, pick, show, grid}.
bool specFrom(const json::Value& args, Spec& s, std::string& why);
bool analyzeOptionsFrom(const json::Value& args, AnalyzeOptions& o, std::string& why);

}  // namespace dn::proportion::dynamic
