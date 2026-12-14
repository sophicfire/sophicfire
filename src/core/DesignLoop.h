// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 55 (docs/commands/batch55_plan.md): the AI's design loop. A variant is one way of building something: the same
// calls (a plan's calls, or command lines) with some values put in ("Box 0,0,0 {w},{d},0 {h}"). A sweep builds every
// variant on a copy of the model (MCP's design_loop op=sweep: a dry-run plan each, taken back), measures it, ranks the
// variants by what the AI asked for and draws them side by side; the ones chosen are built for real as design options
// (51C) with the reasons written down.
//
// This part has no Qt: the values and the variants (55A), the metrics measured on a document and the ranking (55B), the
// table and the contact sheet's request (55C), the record kept in the document (55D). The MCP bridge (McpDesignLoop.cpp)
// runs the loop and the window (MainWindowMcpDesignLoop.cpp) measures and draws.
//
// Our own design and code.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/nodes/Json.h"

namespace dn::designloop {

// ---------------------------------------------------------------- 55A: values and variants

// One value a variant gives a name: a number or a word.
struct Value {
    bool isNumber = true;
    double number = 0;
    std::string text;
    std::string shown() const;  // "30", "0.25", "north"
};

struct Param {
    std::string name;
    std::vector<Value> values;
};

struct Variant {
    int id = 0;  // from 1, in the order built
    std::vector<std::pair<std::string, Value>> values;
    std::string label() const;  // "w=30 h=40 twist=15"
    const Value* find(const std::string& name) const;
};

// params: {"w": [20, 30], "h": {"from": 10, "to": 40, "steps": 4}, "roof": ["flat", "sloped"]} (an object; its keys
// come in name order). False with `why` for a bad one.
bool parseParams(const json::Value& params, std::vector<Param>& out, std::string* why);
// The variants: mode "grid" (every combination, the first parameter by name changing slowest), "random" (`count` drawn from the
// combinations without repeats, `seed`), "list" (`list`: [{"w": 20, "h": 30}, ...], each value a number or a word). At
// most `cap`; `total` the number there would be without it. False with `why`.
bool variants(const std::vector<Param>& params, const std::string& mode, int count, unsigned seed, const json::Value* list, int cap,
              std::vector<Variant>& out, int* total, std::string* why);

// The calls with a variant's values put in: a string that is just "{expr}" becomes the expression's number (or the
// word, when it names a word parameter); "{expr}" inside a string becomes its text; expressions read the numeric
// values (nodes::evaluateExpression: + - * / ^, min, max, round ...). "{{" and "}}" stay single braces. False with `why`
// naming the place.
bool substitute(const json::Value& in, const Variant& v, json::Value& out, std::string* why);

// ---------------------------------------------------------------- measuring a variant

// What the document holds while a variant stands: the objects its calls made; the masses among them (closed solids and
// meshes that are no building's pieces: BuildingFromMass's own masses count, hidden or not); the context is what was
// there before and is shown.
std::vector<ObjectId> madeMasses(const Document& doc, const std::vector<ObjectId>& made);

// The quick numbers every variant gets (55A): objects (made), masses, height (m), volume (m3).
std::map<std::string, double> basicNumbers(const Document& doc, const std::vector<ObjectId>& made);

// The variant as one diagram tile: the made objects shown (draw "building") or its masses only ("masses"), the
// context drawn as context. Geometry is shared, so it outlives the copy it was taken from.
DiagramStep capture(const Document& doc, const std::vector<ObjectId>& made, const std::string& draw);

// ---------------------------------------------------------------- results

struct Result {
    Variant variant;
    bool ok = false;
    std::string error;                  // why it failed (the call and the reason)
    std::map<std::string, double> metrics;
    std::vector<std::string> notes;     // a metric that could not be measured ...
    double buildSeconds = 0, measureSeconds = 0;
};

// A number shown short: "12 480", "3.5", "0.032".
std::string numberText(double v);

// ---------------------------------------------------------------- 55B: metrics and scoring

// The winter-sun reading for `sun` and `sun_ok` (AnalysisCode's sunlight: the facades' patches facing the sun over the
// effective period, the variant's masses and the shown context in the way). Defaults: 31.23 N 121.47 E, UTC+8,
// 20 January, 8 to 16 h true solar time, 2 hours wanted, patches of about 3 m.
struct SunOptions {
    double latitude = 31.23, longitude = 121.47, timeZone = 8;
    int month = 1, day = 20;
    double start = 8, end = 16, required = 2;
    double patch = 3;  // metres
};
bool parseSun(const json::Value& v, SunOptions& out, std::string* why);

// The metrics the window measures on a variant (lengths in metres, areas in m2): gfa floors footprint far coverage (the
// schedule of the variant's objects, 51B; with no floors, estimated from the masses at 3.2 m a storey) height volume
// envelope compactness masses objects (its masses: madeMasses) sun sun_ok (the sunlight).
const std::vector<std::string>& documentMetrics();
bool isDocumentMetric(const std::string& name);
std::string metricUnit(const std::string& name);  // "m2", "m", "m3", "1/m", "h", "%", ""
// Those of `wanted` (and the basic ones), measured; `notes` says what was estimated or could not be read.
std::map<std::string, double> measure(const Document& doc, const std::vector<ObjectId>& made, const std::vector<std::string>& wanted,
                                      const SunOptions& sun, std::vector<std::string>* notes = nullptr);

// One part of a score: score=[{"metric": "gfa", "goal": "max", "weight": 2}, {"metric": "height", "goal": "target",
// "target": 45}, {"metric": "far", "goal": "range", "range": [2.5, 3]}, {"metric": "far", "limit": [null, 3.2]}].
// goal max | min | target | range; an item with only a limit has weight 0 (a rule, not a wish).
struct ScoreItem {
    std::string metric;
    std::string goal = "max";
    double weight = 1;
    double target = 0, lo = 0, hi = 0;  // target; range
    std::optional<double> limitLo, limitHi;
    std::string text() const;  // "gfa max x2", "height near 45", "far at most 3.2"
};
bool parseScore(const json::Value& v, std::vector<ScoreItem>& out, std::string* why);

struct Ranked {
    int index = -1;      // into the results
    int rank = 0;        // from 1; 0 for a variant that failed to build
    double score = 0;    // 0..100
    bool within = true;  // every limit held
    std::vector<std::string> over;                      // "far 3.4, over 3.2 by 0.2"
    std::vector<std::pair<std::string, double>> parts;  // each wish's points (metric, points)
};
// Each wish normalised over the variants that were built (the best 1, the worst 0; all equal: 1), times its weight,
// summed to 0..100. The order: those within every limit by score, then those over a limit by score, then the failed.
std::vector<Ranked> rank(const std::vector<Result>& results, const std::vector<ScoreItem>& items);
// "V07 is first (82): gfa 8 640 m2 (+31 points), sun 3.1 h (+18 points); V03 next (78) ..." for the answer.
std::string whyFirst(const std::vector<Result>& results, const std::vector<Ranked>& ranked, const std::vector<ScoreItem>& items);
// The metrics a sweep must measure: those named in `metrics` and in the score, once each, in that order.
std::vector<std::string> metricsNeeded(const std::vector<std::string>& metrics, const std::vector<ScoreItem>& items);

// ---------------------------------------------------------------- 55C: the table and the sheet

struct Table {
    std::vector<std::string> head;
    std::vector<std::vector<std::string>> rows;  // in rank order (the failed last)
};
// rank, id, each parameter, each metric (with its unit), score, limits ("over: far 3.4 ..." or "ok"), build seconds.
Table table(const std::vector<Param>& params, const std::vector<Result>& results, const std::vector<Ranked>& ranked,
            const std::vector<std::string>& metrics);
std::string tableText(const Table& t);      // one line a row, " | " between
std::string tableMarkdown(const Table& t);  // a Markdown table
std::string tableCsv(const Table& t);
std::string variantName(int id);            // "V07"

// The contact sheet: the variants' tiles (as captured) in the order given, each with its title and caption, one view
// and scale for all; `columns` 0: about square (at most 6).
DiagramRequest sheetRequest(std::vector<DiagramStep> tiles, double metersPerUnit, bool plan, int columns);

// ---------------------------------------------------------------- 55D: the record kept in the document

// The document text DNURBS.DesignLoop: {"sweeps": [record, ...]}, a record per sweep name (written again when the same
// name is recorded). A record: name, brief, params (text), score (text), table (head and rows), chosen, why, against
// {"V03": "..."}, next, kept [{"variant": 3, "group": "...", "option": "V03"}], time.
constexpr const char* kRecordKey = "DNURBS.DesignLoop";
std::vector<json::Value> records(const Document& doc);
// The text with `rec` put in (by its name; its fields merged over the old record's).
std::string withRecord(const std::string& text, const json::Value& rec);
// The written record: the brief, what varied, how it was scored, the table, the choice and why, the others and why
// not, what next; Markdown.
std::string reportMarkdown(const json::Value& rec);

}  // namespace dn::designloop
