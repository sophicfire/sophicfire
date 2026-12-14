// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47C (docs/commands/tracery.md section 14): a tracery design in a document: a motif's graph (core/TraceryMotifs.h,
// kept as 47A keeps graphs), its curves on two layers (Tracery::Construction: the construction circles and lines;
// Tracery::Skeleton: the bars' centre lines) and its bars (core/TraceryBars.h) as one object on Tracery::Bars: a flat
// region, or a closed solid when the depth is above 0.
//
// The graph is what the design is: its roots hold every option (n, S, w, layers, depth ...). Change a root or a step
// (TraceryGraph, dn.tracery) and at the end of that undo step the bars are made again from the graph (a step end hook,
// so construction history does not take it for a change of the bars on their own).
//
// History: when history records, the bars carry the Tracery command's record (its options as values, no parents).
// Changing a value (set_history_value, get_object's made_by) makes the bars again from the options and, at the end of
// that step, the graph's roots follow (its steps written again when the change is one of structure: frame, motif,
// cusps, lights, levels), its curves and bars with them. Edits of the graph keep the record's values in step.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/TraceryBars.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"

namespace dn::tracery {

inline constexpr const char* kBarsKey = "DNURBS.TraceryBars";              // on the bars: the graph's name
inline constexpr const char* kBarsSigKey = "DNURBS.TraceryBars.sig";       // the graph the bars were made from
inline constexpr const char* kBarsSyncKey = "DNURBS.TraceryBars.sync";     // the history values the graph last took
inline constexpr const char* kBarsStructKey = "DNURBS.TraceryBars.steps";  // the structure the steps were written for

struct DesignLayers {
    int construction = -1, skeleton = -1, bars = -1;
};
// The three layers (sublayers of "Tracery"), found or made.
DesignLayers designLayers(Document& doc);

// "Tracery1", "Tracery2" ...: the first name no graph has.
std::string nextDesignName(const Document& doc);

// The bars of an evaluated graph, by its roots w, layers and depth (bar 6, one layer, flat when it has none).
std::unique_ptr<ON_Brep> makeBars(const Graph& g, const Evaluation& e, double tol, std::string& why, BarRegions* regions = nullptr);

struct DesignResult {
    bool ok = false;
    ApplyResult apply;
    ObjectId bars = 0;
    BarRegions regions;
    std::string summary;
};
// A design added: the graph's curves on their layers and its bars; the bars carry the Tracery history record when
// `recordHistory` (and history records). One undo step `step`, or part of the open one.
DesignResult addDesign(Document& doc, Graph g, const std::string& step, bool recordHist);

// A design changed to another spec in place (Tracery opened again on it): the same structure keeps its steps, edited or not,
// and takes the values; another one is written afresh on the same plane. The bars follow at the end of the step.
bool changeDesign(Document& doc, const std::string& name, const MotifSpec& s, const std::string& step, std::string& why);

// The bars object of a graph (0: none) and the designs there are (graphs with bars).
ObjectId barsOf(const Document& doc, const std::string& graph);
std::vector<std::string> designNames(const Document& doc);

// What the step end hook does for every design, now (for tests and run_code): the graph follows the bars' history
// values that changed, then curves and bars follow the graph. Inside an open undo step. Lines said, one per design that
// changed.
std::vector<std::string> followDesigns(Document& doc);

// The history record's values and plane for a spec (the Tracery command's record; HistoryBuild "Tracery").
std::map<std::string, double> historyValues(const MotifSpec& s);

}  // namespace dn::tracery
