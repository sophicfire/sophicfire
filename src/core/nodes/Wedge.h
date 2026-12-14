// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44E (docs/commands/nodes_wedge.md): wedging, i.e. trying a graph over a set of parameter values in bulk. A Wedge
// node ("wedge") names its parameters by links into its Parameters input (sliders, numbers, integers, yes/no toggles:
// directly or through a List or reroute points, as the solver's Genome) and its metrics by links into Metrics (any
// output that gives numbers or yes/no: a pass rate, a floor area, a comfort share). Each parameter gets a list of values
// (prop "wedge.values.<node id>": "10,20,30" or a range "10..30:5" (5 values) or "10..30 step 5"); the variants are
// every combination (the first parameter changes slowest) or a seeded random sample of them, at most a cap.
//
// A variant is computed on a copy of the graph (the parameters set, what follows them computed again) and kept in a
// cache: in memory and as a file per variant in <cache folder>/wedge (core/nodes/NodeCache.h's folder and file format),
// under a key of the graph's content with those values (positions on the canvas and the Wedge nodes themselves left
// out) and the metric outputs. Running again computes only the variants whose key is new.
//
// What a variant keeps: each metric output's numbers (summed up afterwards as first / sum / mean / min / max / count, so
// changing the summary needs no recompute) and the geometry to draw its thumbnail (the Wedge node's Show input when
// linked, else every previewed node's geometry; Context drawn faint). The comparison sheet is drawn by the diagram
// engine (core/Diagram.h) in one view and scale for every variant, a tile each, its values and metrics in the text band.
// Our own design and code, written from the general public idea of wedging and task graphs.
// No Qt here.

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/nodes/NodeKinds.h"

namespace dn::nodes::wedge {

constexpr const char* kWedgeKind = "wedge";

// One parameter: a node whose Value is set for each variant.
struct Param {
    NodeId node = 0;
    std::string kind;   // slider, number, integer, boolean
    std::string label;  // its name (prop "name") or "<Kind> <id>"
    std::string text;   // the values as typed (prop "wedge.values.<id>"); empty: the node's own value only
    std::vector<double> values;  // parsed (yes/no as 1 / 0)
    double current = 0;          // the value it has in the graph now
};

// How a metric's numbers are summed up into one.
enum class Summary { First, Sum, Mean, Min, Max, Count };
std::string summaryName(Summary s);
std::optional<Summary> summaryFromName(const std::string& s);

struct Metric {
    NodeId node = 0;
    std::string output;
    std::string label;       // prop label, else "<node name>.<output>"
    Summary summary = Summary::First;
    bool maximize = true;    // which end is best (highlighted)
    std::string key() const;  // "<id>.<output>": its props are "wedge.metric.<key>"
};

struct Spec {
    NodeId wedge = 0;
    std::vector<Param> params;
    std::vector<Metric> metrics;
    bool random = false;     // a seeded random sample instead of all combinations
    int sample = 20;         // random: how many
    unsigned seed = 1;
    int cap = 200;           // never more variants than this in a run
    std::string salt;        // Clear Cache changes it
};

// Values typed for a parameter: "10, 20, 30", "10..30:5" (five values from 10 to 30), "10..30 step 5", "yes,no" /
// "true,false" / "on,off", or a mix ("1, 5..9:3"). Integers and toggles are rounded (a toggle: 0 or 1; duplicates kept
// once, in order). Empty with `why` when the text cannot be read or gives more than 10,000 values.
std::vector<double> parseValues(const std::string& text, const std::string& kind, std::string* why = nullptr);
// The values written back as typed text ("10, 20, 30"; toggles "no, yes").
std::string valuesText(const std::vector<double>& values, const std::string& kind);

// The Wedge node's definition read from the graph (its links and props). Problems (a parameter that is not a slider,
// number, integer or toggle; a metric output that is gone; values that cannot be read) are listed in `problems`.
Spec readSpec(const Graph& g, NodeId wedge, std::vector<std::string>* problems = nullptr);
// The node kinds a parameter can be.
bool isParameterKind(const std::string& kind);

// Every combination's count (the product of the parameters' value counts; parameters with no values count once, at
// their current value). Saturates at 2^62.
unsigned long long combinationCount(const Spec& s);
// The values of combination `index` (the first parameter changes slowest).
std::vector<double> combination(const Spec& s, unsigned long long index);
// The combinations a run computes, by index: all (in order) or a seeded random sample of distinct ones (sorted), never
// more than the cap. `capped` tells when the cap cut it short.
std::vector<unsigned long long> variantIndices(const Spec& s, bool* capped = nullptr);

// One computed variant.
struct Variant {
    unsigned long long index = 0;
    std::vector<double> values;               // one per parameter
    std::vector<Data> raw;                    // one per metric: the output's items
    std::vector<std::optional<double>> metrics;  // one per metric: summed up (none: no number)
    std::vector<std::shared_ptr<const ON_Geometry>> shown, context;  // the thumbnail's geometry
    std::string error;                        // the first node that failed in this variant, said plainly
    bool cached = false;                      // read from the cache (memory or file), not computed
    double ms = 0;                            // how long it took to compute (0 when cached)
    std::string key;
};
// Sums up a metric's items (numbers, integers, yes/no as 1/0, texts that read as numbers).
std::optional<double> summarize(const Data& items, Summary s);
void summarizeAll(const Spec& s, Variant& v);

// The key of a variant: the graph's content with these values (canvas places and Wedge nodes left out), the metric
// outputs and the salt.
std::string variantKey(const Graph& g, const Spec& s, const std::vector<double>& values);
// Puts a variant's values into a graph (each parameter's Value); what follows becomes dirty.
void setValues(Graph& g, const Spec& s, const std::vector<double>& values);

// The cache: a variant by key, in memory (this process) or in its file. The folder: <cacheFolder()>/wedge.
std::string variantFile(const std::string& key);
bool readCached(const std::string& key, size_t metricCount, Variant& v);
void writeCached(const Variant& v);
// Forgets the variants in memory (files stay; a new salt is how a graph's are dropped).
void clearMemoryCache();
// How many variants the memory cache holds (tests).
size_t memoryCacheSize();

// Computes the variants with these indices on `copy` (a copy of the graph the run may change), reading the cache first.
// `done` is told after each (its index in `indices`); `stop` set ends the run after the variant under way.
struct RunStats {
    int computed = 0, cached = 0, failed = 0;
    bool stopped = false;
    double ms = 0;
};
RunStats run(Graph& copy, const Spec& s, const std::vector<unsigned long long>& indices, EvalContext& ctx, std::vector<Variant>& out,
             const std::function<void(size_t, const Variant&)>& done = {}, const std::atomic<bool>* stop = nullptr, bool useCache = true);

// A rough time for a run before it starts: the computed time of the nodes that follow the parameters (from the last
// compute of the graph) times the variants not in the cache. Milliseconds; per variant in `perVariant`.
double estimateMs(const Graph& g, const Spec& s, const std::vector<unsigned long long>& indices, double* perVariant = nullptr, int* uncached = nullptr);

// The best variant of each metric (by its goal), as an index into `variants`; -1 when no variant has that metric.
std::vector<int> bestPerMetric(const Spec& s, const std::vector<Variant>& variants);

// Writes a variant's values into the graph (the caller makes it one undo step).
bool apply(Graph& g, const Spec& s, const Variant& v, std::string* why = nullptr);

// The table as CSV (a header row, then a row a variant: index, each parameter, each metric; a best column naming the
// metrics it is best in). Text is quoted when it needs to be.
std::string csv(const Spec& s, const std::vector<Variant>& variants);

// The comparison sheet: one tile a variant (in the order given), every tile drawn from one fixed axonometric view at one
// scale; the band names the variant ("V03  H 30 · ROT 15 · SB 12") and gives its metrics, the best ones marked.
struct SheetOptions {
    const DiagramStyle* style = nullptr;
    int columns = 0;          // 0: about square
    double metersPerUnit = 1;
    std::string title;        // a first line of the band of the first tile (optional)
};
DiagramSheet sheet(const Spec& s, const std::vector<Variant>& variants, const SheetOptions& o = {});
// The text of a variant's band: its title (values) and caption (metrics).
std::string variantTitle(const Spec& s, const Variant& v);
std::string variantTitleFull(const Spec& s, const Variant& v);  // never shortened (the window, MCP)
std::string variantCaption(const Spec& s, const Variant& v, const std::vector<int>& best, int self);

// Writes the definition back into the wedge node's props (values texts, metric summaries and goals, mode, sample, seed,
// cap). Props only: nothing computes again.
void writeSpecProps(Graph& g, const Spec& s);
// A short label of a number for tables ("30", "0.25", "4 320").
std::string numberText(double v);

}  // namespace dn::nodes::wedge
