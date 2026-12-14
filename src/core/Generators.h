// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card CODEGEN (docs/commands/code_generators.md): code generators kept in the model as parametric, re-runnable objects.
// "Compute with code, land with commands": a generator is a script (run_code's JavaScript, its `dn` library) saved under
// a name with typed parameters (number, integer, boolean, text, point, list), their defaults and ranges. RunGenerator
// runs it with values: the script works in a model of its own (a scratch document: what it makes there is all it gives),
// and what it made lands in the model as ordinary objects, one undo step, with the run kept:
//   - made_by names the generator and its values (get_object), and set_history_value {id, key, value} runs it again with
//     one value changed: the new objects take the old ones' places and keep their ids when the counts match (said when
//     they do not);
//   - the steps done on its objects after the run (Crease, FitBase, SectionCage Id= edits, moves ...) are kept with the
//     run as the command lines the "All actions" page writes for them, and are run again after a re-run on the same
//     objects; a modifier stack on an object stays on it (its base is what the generator gives);
//   - the RunGenerator line (RunGenerator Name=X length=4500 ...; RunGenerator Id=5 length=4200 for a re-run) replays:
//     the script and its parameters are kept in the model's file (document text DNURBS.Generators).
// Safety: a script runs only when it is unchanged since it was saved here (its SHA-256 kept with it) and its hash is one
// this DNURBS trusts (saved here, or allowed by the person); anything else (a model from elsewhere, a script changed in
// the file) is asked about before it runs (Trust::ask), never run silently. The MCP tiers are the window's (Full to save
// and to start a generator, Modeling for a re-run of a trusted one). Commands a script plays go through the guard the
// window sets (domains paused for AI clients are refused inside a generator as everywhere else).
//
// Card CODEGEN2 (docs/commands/code_generators.md, "CODEGEN2 完成"):
//   - object inputs: a parameter of type object (one) or objects (a list), given by id or by a unique name. The objects
//     are copied into the scratch model under their own ids before the script runs: the script reads them (dn.get,
//     dn.faces, dn.closestPoint, dn.section, dn.check ...) and may not change or delete them (the run fails, saying so,
//     and nothing lands). A run keeps its inputs' lasting ids; when one of them changes (moved, edited) the run is made
//     again in the same undo step, as history children follow their parents (trusted generators only);
//   - steps after a run are kept with lasting part words (a SectionCage loop by name, a polysurface's edge by its name,
//     else a part found again by where it was on the object): when the topology changes they land on the same named
//     parts or are refused (said), never on whatever part now has the old number.
//
// No Qt: the script engine is the code library's, given through setScriptRunner (code/GeneratorScript.cpp); without it
// (the core's own tests) RunGenerator says so. Answers in English (for the AI client).

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/nodes/Json.h"

namespace dn {
class ActionRecorder;
class Document;
struct Object;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::gen {

// ---- what is kept --------------------------------------------------------------------------------------------------

struct Param {
    std::string name;
    std::string type = "number";  // number, integer, boolean, text, point, list, object, objects (card CODEGEN2)
    json::Value value;            // the default
    std::optional<double> min, max, step;
    std::string about;
};

struct Generator {
    std::string name, code, about;
    std::vector<Param> params;
    std::string sha256;  // the code's SHA-256 (hex) when it was saved
    const Param* param(const std::string& name) const;  // any case
};

// One run of a generator: what it made (by lasting id, in the order the script made them) and with which values.
struct Run {
    std::string id;  // "r1", "r2" ...
    std::string generator;
    json::Value values = json::Value::object();  // name -> value, every parameter
    std::vector<ON_UUID> objects;
    // Card CODEGEN2: the objects its object parameters named when it last ran (lasting ids): a change to one of them
    // makes the run again.
    std::vector<ON_UUID> inputs;
    // Steps done on its objects after the run, each as the lines that do it again ("SelNone", "SelID #5", "FitBase ...").
    std::vector<std::vector<std::string>> after;
};

struct Store {
    std::vector<Generator> generators;
    std::vector<Run> runs;
    int nextRun = 1;
};

inline constexpr const char* kKey = "DNURBS.Generators";
Store readStore(const Document& doc);
std::string storeText(const Store& s);
// Written as one change of the open undo step (a step of its own named `step` when none is open).
void writeStore(Document& doc, const Store& s, const std::string& step);

const Generator* findGenerator(const Store& s, const std::string& name);
// The run an object belongs to (nullptr: none).
const Run* runOfObject(const Store& s, const Document& doc, ObjectId id);
// Its objects there now, in slot order (gone ones left out).
std::vector<ObjectId> runObjects(const Run& r, const Document& doc);

// ---- names, parameters, values ---------------------------------------------------------------------------------------

bool validName(const std::string& name);
// A parameter from its JSON: {"type", "value", "min", "max", "step", "about"}, or a bare value (its type from it: a number,
// true/false, text, a list of three numbers is a point, any other list a list).
std::optional<Param> paramFromJson(const std::string& name, const json::Value& v, std::string* why);
json::Value paramJson(const Param& p);
// Parameters declared in the script's comments, one a line:
//   // @param length number 4500 min=3000 max=6000 step=10 the car's length
//   // @param closed boolean true
//   // @param base point 0,0,0
//   // @param stations list 0;800;1600
std::vector<Param> paramsFromComments(const std::string& code, std::string* why);
// A value for a parameter, from a word typed on a RunGenerator line or from JSON (set_history_value, run_code): read as
// its type, a number kept in its range (`note` says when it was moved into it, or rounded for an integer).
std::optional<json::Value> valueOfWord(const Param& p, const std::string& word, std::string* why, std::string* note);
std::optional<json::Value> valueOfJson(const Param& p, const json::Value& v, std::string* why, std::string* note);
// The value as typed on a RunGenerator line (4500, Yes, "two words", 1,2,3, 0;800;1600; an object 7 or Reference, objects
// 7;9).
std::string valueWord(const Param& p, const json::Value& v);
// "length=4500 width=2000 ..." in the parameters' order.
std::string valuesWords(const Generator& g, const json::Value& values);

// ---- trust -----------------------------------------------------------------------------------------------------------

std::string digest(const std::string& code);  // SHA-256 (hex)
// The stored code is what was saved (its hash matches the one kept with it).
bool unchanged(const Generator& g);
struct Trust {
    std::function<bool(const std::string& digest)> known;     // a yes kept from before (the window's settings)
    std::function<void(const std::string& digest)> remember;  // keep a yes
    // Ask the person whether the script may run (`why`: what is new about it); false: no, or nobody to ask. Null: a no.
    std::function<bool(const Generator& g, const std::string& why)> ask;
};
void setTrust(Trust t);
// The hashes allowed in this session forgotten (the kept ones are the window's settings): tests, and a person who takes a
// yes back.
void forgetTrust();
// Unchanged and its hash trusted here (saved here, or allowed). Never asks.
bool trusted(const Generator& g);
void trust(const Generator& g);
// Trusted, else asked (and a yes kept); false with `why` when it may not run. `changed`: set when the stored code had
// been changed since it was saved (a yes then seals it again: the caller writes the store).
bool allowRun(Generator& g, std::string* why, bool* resealed = nullptr);

// ---- the engine and the guard ---------------------------------------------------------------------------------------

using Guard = std::function<std::string(const std::string& command)>;  // why a command may not run (empty: it may)
void setGuard(Guard g);
std::string guarded(const std::string& command);
struct ScriptOut {
    bool ok = false;
    std::string error;
    int line = 0;
    std::vector<std::string> printed;
};
// Runs the generator's script with `values` (its `params`) in `scratch` (a model with the real one's units holding only
// copies of the object inputs, under their own ids: `inputs`, read only), commands it plays checked by `guard`.
using ScriptRunner = std::function<ScriptOut(Document& scratch, const Generator& g, const json::Value& values, const Guard& guard,
                                             const std::vector<ObjectId>& inputs)>;
void setScriptRunner(ScriptRunner r);
bool hasScriptRunner();

// ---- saving and running ----------------------------------------------------------------------------------------------

// Saves (or replaces) a generator: name and parameters checked, its hash taken and trusted (saved here). Part of the open
// undo step (its own step `step` when none is open).
bool saveGenerator(Document& doc, Generator g, std::string* why, const std::string& step = "Save generator");
bool removeGenerator(Document& doc, const std::string& name, std::string* why, const std::string& step = "Remove generator");
// Card CODEGEN2: saved as above with the "All actions" page told once: what changed before it written first, then `note`
// (a note line), and the save itself taken as seen (no second "done by hand" note for it). `actions` may be null.
bool saveNoted(Document& doc, ActionRecorder* actions, Generator g, std::string* why, const std::string& step, const std::string& note);

struct Outcome {
    bool ok = false;
    std::string why;
    std::string generator, runId;
    json::Value values;
    std::vector<ObjectId> objects;
    bool rerun = false, keptIds = false;
    size_t before = 0;             // a re-run: objects its last run had left
    int replayed = 0;              // steps after it run again
    std::vector<std::string> failed;   // steps after it that did not run again (with why)
    std::vector<std::string> notes;    // values moved into their range ...
    std::vector<std::string> printed;  // the script's print()
    std::string line;              // the RunGenerator line that does it again
    std::vector<ObjectId> inputs;  // card CODEGEN2: the objects its object parameters named
    double seconds = 0;            // card GENSLIDER: how long it took (the script and the landing)
};
// Inside an open undo step (the RunGenerator command's). `typed`: name=value words for its parameters (the rest keep their
// defaults, or for a re-run the run's values).
Outcome runGenerator(Document& doc, const std::string& name, const std::vector<std::pair<std::string, std::string>>& typed);
Outcome rerunGenerator(Document& doc, ObjectId anyObjectOfTheRun, const std::vector<std::pair<std::string, std::string>>& typed);
// The answer said for an outcome.
std::string outcomeText(const Outcome& o);

// ---- card GENSLIDER: the slider panel (docs/commands/code_generators.md §10) ---------------------------------------------

// How long a generator's last run took in this session (the script and the landing, seconds; the run `runId` first, else
// the generator's latest run of any). Negative: not run here yet (a model just opened).
double lastRunSeconds(const std::string& generator, const std::string& runId = {});
// A run quicker than this is made again while a slider is dragged; a slower one when it is let go.
inline constexpr double kLiveBelowSeconds = 0.2;
// The range and steps a number or integer parameter's slider covers: its min and max when it has them, else around the
// value it has now (`bounded` false: the slider's ends are only where it starts, the number box goes past them). step:
// its own, 1 for an integer without one, else a thousandth of the range.
struct SliderScale {
    double min = 0, max = 1, step = 0.001;
    bool integer = false, boundedBelow = false, boundedAbove = false;
};
SliderScale sliderScale(const Param& p, double now);
// A value a slider or number box gives, kept in the parameter's range and on its steps (counted from its min, else from
// 0; an integer a whole number).
double snapValue(const Param& p, double v);
// What a client drives the parameter with (get_object's made_by.generator.params): slider (number, integer), switch
// (boolean), point (three numbers), text, or field (list, object, objects: typed as on the RunGenerator line).
std::string controlOf(const Param& p);

// ---- steps after a run -----------------------------------------------------------------------------------------------

// A command that ended and changed `changed`: its lines kept with the run(s) those objects belong to, joined to the last
// undo step (undoing the step takes them away again). Commands that are the generator's own (RunGenerator) or work on
// the modifier stack (kept on the object anyway) are not kept.
void noteStepAfter(Document& doc, const std::string& command, const std::vector<ObjectId>& changed, const std::vector<std::string>& lines);
bool keptAfter(const std::string& command);
// Card CODEGEN2: whether the model holds generators at all (cheap: the document text is there).
bool any(const Document& doc);
// Whether the object is one a generator run made (the steps on it are then kept with lasting part words).
bool madeByRun(const Document& doc, ObjectId id);

// ---- following the inputs (card CODEGEN2) ------------------------------------------------------------------------------

// Called at the end of every undo step (a step end hook): the runs one of whose inputs the step changed are made again,
// in the step. Runs of a generator not trusted here are not (said). The objects so made again in the last step: a
// command that only moved an input is not kept as a step after the run.
const std::vector<ObjectId>& followedInLastStep();
// What the ask says about why (the window translates these two).
inline constexpr const char* kWhyChanged = "its script was changed since it was saved (its SHA-256 no longer matches the one kept with it)";
inline constexpr const char* kWhyForeign = "its script was not saved in this Sophicfire (a model from elsewhere): it has not run here yet";

// ---- reading -----------------------------------------------------------------------------------------------------------

// The model's generators, each with its parameters and runs (RunGenerator alone, run_code list=true).
std::string listText(const Document& doc);
// One generator with its code (run_code generator=NAME).
std::string generatorText(const Document& doc, const std::string& name);
// What made_by says for a generator's object: generator, run, values, parameters and how to change them.
struct ObjectGen {
    const Generator* generator = nullptr;
    const Run* run = nullptr;
    int slot = 0;
};
std::optional<ObjectGen> objectGenerator(const Store& s, const Document& doc, const Object& o);

}  // namespace dn::gen
