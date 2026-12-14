// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47F (docs/commands/batch47_tracery.md, docs/commands/tracery.md section 17): the construction drawing as a plate,
// side by side with the finished tracery, and its replay one step at a time.
//
// The left figure is the construction, drawn the way an old geometry plate draws it: construction circles and lines in
// fine dashed red, only the parts of a big circle that are used (short strokes through the points found on it, the arcs
// drawn on it), lines only between the points on them; centres marked + (struck about a given point) or * (found by
// tangency or through three points); a radius line with an arrow from a circle's centre to each point where it
// touches another; points lettered A, B, C ... and new centres a, b, c ... (a legend gives each letter's step); the
// centre lines in fine ink. The right figure is the finished tracery: the bars in ink (moulding layers and solid steps
// in tones), or a pattern's cut field, or the solid's outline with its rings.
//
// The replay walks the same drawing through its stages: the givens, each step, each product, the bars, the pattern, the
// solid; the view stays put, the step just made is drawn stronger and named in the caption.

#include <optional>
#include <string>
#include <vector>

#include "core/TraceryBars.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::json {
struct Value;
}

namespace dn::tracery {

// What the finished figure shows at one stage: regions filled by the even-odd rule, tones inside them (moulding layers,
// a solid's rings: each list of loops drawn as a darker band inside the last), ridges (a round wire's crest) and a line
// of words under it.
struct PlateSheet {
    std::vector<BarLoop> loops;
    std::vector<std::vector<BarLoop>> tones;
    std::vector<ProductCurve> ridges;
    std::string caption;
    bool empty() const { return loops.empty(); }
};

// Everything one plate draws: the construction (a graph worked out) and the finished stages there are.
struct PlateSource {
    std::string name;            // as asked for
    std::string kind = "graph";  // graph, design, pattern, solid
    Graph graph;                 // the construction: the graph, the design's graph, the pattern's cell
    Evaluation eval;
    PlateSheet bars;             // the graph's bars (a design's, or a plain graph with a root w), when there are
    PlateSheet pattern;          // a pattern's cut field
    PlateSheet solid;            // a solid grown from the design or pattern
    std::string patternName, solidName;
};

// A plate's source by the name of a graph, design, pattern or solid (or a tracery object's id: its curves, bars,
// pattern or solid); nothing with `why`.
std::optional<PlateSource> plateSource(const Document& doc, const std::string& name, std::string& why);
std::optional<PlateSource> plateSource(const Document& doc, ObjectId id, std::string& why);
// A graph alone (no document): its bars from its root w when it has one.
PlateSource plateSource(const Graph& g);
// The name of the tracery graph, design, pattern or solid an object belongs to (empty when none).
std::string traceryNameOf(const Document& doc, ObjectId id);

// One stage of the replay.
struct PlateStage {
    std::string kind;     // given, step, product, bars, pattern, solid
    std::string name;     // the item's or product's name (given: empty)
    std::string label;    // its letters on the plate (A, a ...), when it has some
    std::string line;     // its line of step text, or what the stage shows
    std::string note;     // why (the step's note)
    int item = -1;        // the last item shown (index in the graph)
    int product = -1;     // the last product shown (-1: none yet)
};
std::vector<PlateStage> plateStages(const PlateSource& src);

struct PlateOptions {
    int width = 1400;           // pixels across the whole plate
    int stage = -1;             // replay: the stage drawn (index in plateStages), -1 the whole
    bool letters = true;        // points and centres lettered A, B ... / a, b ... (else the graph's own names)
    bool legend = true;         // the letters' steps listed under the figures
    bool construction = true;   // the left figure
    bool finished = true;       // the right figure
    std::string title;          // over the plate (empty: the source's name)
};
// The plate as SVG text.
std::string plateSvg(const PlateSource& src, const PlateOptions& o = {});

// The letters the plate gives (the graph's name of a point or a circle -> its letters), in the plate's order.
std::vector<std::pair<std::string, std::string>> plateLetters(const PlateSource& src);

// run_code's dn.tracery.plate(name, {stage, letters, legend, width, frames}): {svg, stages: [...], letters, count}; with
// frames: true every stage's svg too.
json::Value plateCall(const Document& doc, const std::string& name, const json::Value& data, std::string& why);

}  // namespace dn::tracery
