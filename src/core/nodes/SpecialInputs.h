// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the sums behind the special input nodes, apart from their
// widgets on the canvas (src/NodeInputsUi.*): graph mapper curves, colour gradients, value lists, the data dam's held
// data and the evolutionary solver (Evolve.h). Our own formulas; settings are kept in the node's props as text, so they
// are saved in the file and undone with the graph.

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes::special {

// ---- graph mapper: a function of x in 0..1 (then scaled to the node's domain), drawn and edited on the node.
// Types: "linear" (y at 0, y at 1), "bezier" (y0, x1, y1, x2, y2, y3), "sine" (amplitude, frequency, phase, offset),
// "parabola" (vertex x, vertex y, steepness), "gaussian" (centre, width, height), "power" (exponent),
// "sigmoid" (centre, steepness), "sqrt" (none), "conic" (none: a quarter circle), "free" (x0, y0, x1, y1 ...: a smooth
// curve through 2 to 32 points a person places; card NODEGAP2).
const std::vector<std::string>& graphTypes();
std::vector<double> graphDefaults(const std::string& type);
double graphValue(const std::string& type, const std::vector<double>& params, double x);
// The handles a person drags (in 0..1 coordinates) and the parameters after handle `i` is dragged to `at`.
std::vector<std::pair<double, double>> graphHandles(const std::string& type, const std::vector<double>& params);
std::vector<double> dragGraphHandle(const std::string& type, std::vector<double> params, int i, double x, double y);
// "a,b,c" <-> numbers (missing or unreadable values take the type's defaults).
std::vector<double> readParams(const std::string& type, const std::string& text);
std::string paramsText(const std::vector<double>& p);
// A "free" graph's points: one more at (x, y) (at most 32), or point i taken away (2 stay at least).
std::vector<double> addGraphPoint(std::vector<double> params, double x, double y);
std::vector<double> removeGraphPoint(std::vector<double> params, int i);
// Card N-C (docs/commands/node_editor_gh.md): what a type's parameters are called (as the list above), and a graph
// mapper set from its control points the way a person drags them, handle 0 first: "x,y;x,y ..." (fewer points move
// fewer handles). False (and `why`) when the type is unknown or a point cannot be read.
std::vector<std::string> graphParamNames(const std::string& type);
bool graphFromPoints(const std::string& type, std::vector<double> params, const std::string& points, std::vector<double>& out, std::string& why);

// ---- gradient: colour stops "t:#rrggbb;t:#rrggbb ..." (t in 0..1), sorted by t.
struct Stop {
    double t = 0;
    unsigned rgb = 0;  // 0xRRGGBB
};
std::vector<Stop> readStops(const std::string& text);
std::string stopsText(const std::vector<Stop>& stops);
const std::vector<std::pair<std::string, std::string>>& gradientPresets();  // name, stops
unsigned gradientAt(const std::vector<Stop>& stops, double t);           // linear between stops, clamped

// ---- value list: "Name=Value" lines (a line without '=' is both). Selected: indices "0" or "0,2".
struct ListItem {
    std::string name, value;
};
std::vector<ListItem> readListItems(const std::string& text);
std::vector<int> readSelection(const std::string& text, size_t count);

// ---- data dam: what each dam holds, by its own key (kept outside the graph, which the computing thread copies).
struct DamStore {
    Tree held;
    long long released = -1;  // the release count it was taken at
    bool any = false;
};
DamStore damGet(const std::string& key);
void damPut(const std::string& key, const DamStore& s);

// ---- timeline: keys as "t:value;t:value" sorted by t, value between keys linear (held outside them).
std::vector<std::pair<double, double>> readKeys(const std::string& text);
double keysAt(const std::vector<std::pair<double, double>>& keys, double t);

// ---- what lasts only while the program runs (a timer's ticks, a held button, a dam's releases), by a key made of the
// node's id ("timer:12"). Not saved and not undone.
long long counter(const std::string& key);
void setCounter(const std::string& key, long long v);
// The key of a node's live state: `what` ("timer", "button", "dam") and its id.
std::string liveKey(const Node& n, const char* what);

// ---- pictures (Image Sampler, Import Image): read once per file and change time. The window's reader
// (model::modelHooks().readImage) when there is one, else uncompressed BMP and binary PPM (P6) only.
struct Image {
    int width = 0, height = 0;
    std::vector<unsigned> argb;  // rows from the top, 0xAARRGGBB
};
std::shared_ptr<const Image> loadImage(const std::string& path, std::string& error);

}  // namespace dn::nodes::special
