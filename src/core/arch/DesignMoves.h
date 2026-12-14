// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74A (docs/commands/batch74_design_moves_library.md, "74A"): the design-moves library. A design move is a reusable
// design action an AI picks from a client's own words (the effect wanted, the situation, the problem), then runs on a
// mass with the existing executor (the style moves of StyleMoves.h and the style's own fields), varied by a seed. One
// entry a file, data/design_moves/<id>.json, built in (generated/core/DesignMovesData.inc); data/design_moves/schema.json
// is the format.
//
// An entry: id, name, name_zh, found_by {effect, situation, problem} (phrases in both languages, the client's words),
// applies {typology, storeys, climate, site}, steps (executor ops; a number may be a range [lo, hi], a word a choice
// {"one_of": [...]}; a move residents set unit by unit takes a `state` block in 73A's form; {"set": {"roof.cover": ...}}
// sets a style field), fixed, pairs_with, conflicts_with, check (measures computed on the building), status ready |
// partial | needs_op with `missing`, cases (name, architects, year, url, learned: our own words, never plans, sizes or
// images).
//
// Every entry is read when first asked for and checked against the format and against the executor (each step's op is
// one of the library's, each parameter one it reads, within what it takes; ranges well formed; pairs and conflicts name
// real entries; `ready` only when every step runs). An entry that fails is listed with why (problems()), never dropped
// silently: it stays in the library, marked broken.
// Plain C++ and openNURBS, no Qt.

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

class ON_Geometry;

namespace dn::arch::design_moves {

using Json = dn::json::Value;

// ---- the library

// Every entry's id, sorted (the broken ones too).
std::vector<std::string> ids();
// An entry as written; null when there is none.
const Json* entry(const std::string& id);
// The entry's file text as written (describe_move shows it); empty when there is none.
std::string entryText(const std::string& id);
// The format (schema.json).
const Json& schema();
// The format in words, for describe_move name=schema.
std::string formatText();
// What is wrong with the library: "<file>.json: <why>" for each fault (the file still loads; its entry is broken).
std::vector<std::string> problems();
// True when the entry passed every check.
bool usable(const std::string& id);
// Ids by status (ready, partial, needs_op), the broken ones left out.
std::vector<std::string> withStatus(const std::string& status);

// What is wrong with an entry (one not in the library may be given: its pairs and conflicts are then checked against
// the library's ids, `own` added). Empty when it is right.
std::vector<std::string> validate(const Json& entry, const std::set<std::string>& own = {});

// Do these two entries conflict (either names the other in conflicts_with)?
bool conflict(const std::string& a, const std::string& b);

// ---- the executor, as the entries see it

// One parameter an op reads: its kind (number, integer, word, bool, list: a [least, most] pair, object), the range the
// executor clamps a number to, the words it knows.
struct Param {
    std::string key, kind;
    double lo = 0, hi = 0;
    std::vector<std::string> words;
};
// The parameters a library op reads (where it acts too: on, levels ...); null when the op is none of the library's.
const std::vector<Param>* paramsOf(const std::string& op);
// The measures a check may name: the architecture's (ArchFit) and the library's own (below), with what each measures.
std::vector<std::pair<std::string, std::string>> measures();

// ---- finding

// One phrase of an entry's found_by (or its names), for matching a client's words.
struct Phrase {
    std::string id, field;  // field: effect, situation, problem, name
    std::string text;
    bool zh = false;        // has Chinese in it
};
// Every usable entry's phrases.
const std::vector<Phrase>& phraseIndex();
// The words a text is matched by (card 74B): English words of three letters or more (a plural's s taken off), Chinese
// runs in pairs of characters.
std::vector<std::string> wordsOf(const std::string& text);
// Entries by a client's words (English words, Chinese runs by pairs of characters), best first, each with the phrases that
// matched. A plain overlap score; 74B's find_moves ranks with more (typology, climate, conflicts).
struct Hit {
    std::string id;
    double score = 0;
    std::vector<std::string> matched;  // "effect: ...", the phrases that hit
};
std::vector<Hit> match(const std::string& words, int limit = 10);

// ---- running

// An entry's steps made concrete for a seed: every range drawn, every choice made, a state block written in the
// executor's form; the values recorded. The same seed gives the same values.
struct Pick {
    int step = 0;
    std::string key;    // "depth", "drop", "roof.cover", "shutters.states"
    std::string value;  // as given to the executor
    std::string from;   // the range or choice it was drawn from ("[1.2, 1.5]"), empty when written plainly
};
struct Resolved {
    bool ok = false;
    std::string why;
    std::string id;
    int seed = 1;
    Json ops = Json::array();   // the executor's moves ({"op": ..., ...}), in order
    Json fields = Json::object();  // style fields the steps set, by layer ({"roof": {"cover": ...}})
    std::vector<Pick> picks;
    std::vector<std::string> missing;  // what the entry cannot do yet (partial, needs_op)
    std::vector<std::string> variantsMissing;  // card 74I: variants it cannot make yet while its signature runs (any status)
};
// `overrides`: {"<step>.<key>": value} or {"<key>": value} (every step that has the key) laid over the steps before
// drawing (a value or a range).
Resolved resolve(const Json& entry, int seed, const Json& overrides = Json());
Resolved resolve(const std::string& id, int seed, const Json& overrides = Json());

// Card 74D: the mass a move goes on (metres: the plan's long and short sides, the height). A step's `fit` block
// ({"overhang": {"of": "short", "share": [0.4, 0.6], "min": 1.2, "max": 8}}) then draws that value as a share of the
// mass instead of the step's own range (a canopy sized to a small pavilion, a cantilever to a long slab); a check's
// `fit` ({"of": "long", "share": 0.07}) sets its min the same way. Unknown size (0): the written ranges, as before.
struct MassSize {
    double longSide = 0, shortSide = 0, height = 0;
    bool known() const { return longSide > 0 && shortSide > 0; }
    // The side `of` names (long, short, height); 0 when unknown.
    double of(const std::string& which) const;
};
Resolved resolve(const Json& entry, int seed, const Json& overrides, const MassSize& size);
Resolved resolve(const std::string& id, int seed, const Json& overrides, const MassSize& size);
// The size of what the masses' boxes cover together (model units, `metre` a metre).
MassSize massSizeOf(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre);

// A whole style with the resolved entry laid over it: its fields set, its ops appended to the style's moves. False with
// why when the result is no valid style.
bool applyTo(const Json& style, const Resolved& r, Json& out, std::string& why);
// The resolved entry as a style of its own over `parent` (write_style takes it): {"id", "parent", "about", its fields,
// "moves": {"ops": [...]}}; `id` defaults to "move-<entry id>". The parent's own moves are replaced by the entry's.
Json asStyle(const Resolved& r, const std::string& parent = "neutral", const std::string& id = {});

// The entry's checks measured on a building Building Rules made (masses: what it was built on, model units;
// `metre` model units a metre).
struct CheckResult {
    std::string measure, what;
    bool measured = false, pass = false;
    double value = 0;
    std::string miss;  // why it fails or could not be measured
};
std::vector<CheckResult> checks(const Json& entry, const building::Building& b, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre);

// Card 74B: the same checks on a building's pieces as the arch.building node gives them (apply_move measures what it
// baked): each piece's part ("wall", "canopy" ...), kind, storey, its brep and (floors) its area, model units.
struct PieceView {
    std::string part, kind;
    int storey = 0;
    std::shared_ptr<const ON_Geometry> geometry;
    double area = 0;
    std::string role;   // card 74C1: existing, new or joint (old and new parts), "" none
    double joint = 0;   // card 74C1: the joint's size (metres) on its pieces
};
std::vector<CheckResult> checks(const Json& entry, const std::vector<PieceView>& pieces, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double metre);

// ---- card 74B: finding by the client's words and the project's facts (find_moves)

// What the client said and what is known of the project. Empty fields are read from the words where they can be
// ("河边的小民宿": typology house + low, site riverside; "a bus stop in a small town": pavilion + public, village).
struct Query {
    std::string words;
    std::vector<std::string> typology, climate, site;  // the schema's words (applies)
    int storeys = 0;                                    // 0: not known
    std::vector<std::string> with;                      // ids already chosen
    int limit = 8;
};
// The project's facts the words give (typology, climate, site, storeys), each with the words that said it.
struct Reading {
    std::vector<std::string> typology, climate, site;
    int storeys = 0;
    std::vector<std::string> from;  // "河边 -> site riverside"
    std::vector<std::string> placeWords;  // the words that said the site or climate (they count through the fit more than as words)
};
Reading readContext(const std::string& words);
// The storeys a scale word means ("small", "low", "mid", "high", "tower", "小", "高层", "5", "5 storeys"); 0 when none.
int storeysOfScale(const std::string& scale);

struct Found {
    std::string id;
    double score = 0, textScore = 0, fit = 1;
    std::string status;                       // ready, partial, needs_op
    std::vector<std::string> matched;         // "effect: ..." the phrases that hit (best first)
    std::vector<std::string> fits, misfits;   // "typology house", "climate hot-dry (it is for hot, hot-humid)"
    std::vector<std::string> conflictsWith, pairsWith;  // of Query::with
};
struct FindResult {
    Reading read;          // what was read from the words (and not given)
    Query used;            // the query as ranked (given fields, else read ones)
    std::vector<Found> rows;
};
// Ranked: the words' match (effect, situation and problem phrases weighed, Chinese in pairs of characters, a few
// synonyms), times how the entry fits (typology, storeys, climate, site), its status (ready first) and the chosen ones
// (a conflict pushed down, a pair pulled up).
FindResult find(const Query& q);
// find_moves' answer as text.
std::string findText(const FindResult& r);

// describe_move's answer: the entry as written, its steps resolved for `seed` (each value drawn and where from), what it
// lacks (partial, needs_op) and an apply_move call that runs. Empty with why when there is no such entry.
std::string describeText(const std::string& id, int seed, std::string& why);
// "did you mean ..." for an id that is none (the nearest ids), empty when none is near.
std::string nearestIds(const std::string& id);

// ---- card 74B: a style's moves layer may name an entry: {"move": "resident-awnings", "params": {...}, "seed": 3}

// The style with every such reference made into its steps (the ops in its place, the fields set over the style's).
// False with why (a bad id with did-you-mean, a needs_op entry, a parameter the entry cannot take).
bool expandRefs(Json& style, std::string& why);
// What is wrong with the references in a style's moves layer (an id that is none, with did-you-mean; a needs_op entry).
std::vector<std::string> refProblems(const Json& style);
// Does the style's moves layer name any entry?
bool hasRefs(const Json& style);

}  // namespace dn::arch::design_moves
