// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61A (docs/commands/batch61_form_styles.md): the move executor shared by form languages (61) and, later, the
// architecture's signature moves (65B). A style's ordered operation list (sequence.ops in a form language) is turned,
// one operation at a time, into calls of the existing commands and intents (Cylinder + BooleanDifference, the fillet and
// chamfer intents, Contour + Groove, Recess, ScaleNU, Twist, Taper, Bend, the shell and cut_plane intents), in the same
// call vocabulary as core/Intents.h (run_command, select, select_parts, send_input) plus "intent" (a core intent run
// stage by stage). Each operation is translated against the shape as the steps before it left it (which edges are
// sharp, which face is the largest flat one), runs in a scratch document of its own and leaves the shape after it:
//   - an operation that cannot be translated (a move not made yet, or one this shape gives it nothing to work on when it
//     needs something) goes into the gaps with what is missing, never skipped silently;
//   - one that runs and fails keeps the shape as it was and says why;
//   - a document gets one undo step an operation (applyToDocument), so each can be undone on its own, and the whole run
//     can be made again with changed parameters (params laid over the operations by index or name).
// A move kind is registered with its translator (registerMove): 65B adds the architecture's moves (wall slab pulled
// out, light slot, deep eave ...) to the same table and runs them with the same runner. No Qt.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/FormBase.h"
#include "core/Intents.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::form {

using Json = dn::json::Value;

// Card 65B: state a run carries beside its shape (an architectural style move's building: its pieces with their parts,
// storeys and facades; the rules it is made with). A translator reads it (MoveContext::carried) and gives the state
// after it (MoveExpansion::carriedAfter); a step that is not done leaves it as it was. Form languages carry none.
struct Carried {
    virtual ~Carried() = default;
};

// The shape an operation is translated against: the scratch document's target, its box and sides.
struct MoveShape {
    const Document* doc = nullptr;
    ObjectId id = 0;
    const ON_Geometry* geometry = nullptr;
    const ON_Brep* brep = nullptr;  // the target as a polysurface (an extrusion's brep form), when it is one
    ON_BoundingBox box;
    double side[3] = {0, 0, 0};      // the box's sides along x, y, z
    int longAxis = 0, midAxis = 1, shortAxis = 2;
    double minDim() const { return side[shortAxis]; }
    double maxDim() const { return side[longAxis]; }
    ON_3dVector axis(int a) const { return a == 0 ? ON_3dVector::XAxis : a == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis; }
    // An axis named in a move: long, mid, short, x, y, z (fallback when not given).
    int axisNamed(const std::string& name, int fallback) const;
};

// What a translator is given: the whole style, the operation (params laid over), its place in the list.
struct MoveContext {
    const Json* style = nullptr;
    const Json* move = nullptr;
    int index = 0;
    MoveShape shape;
    double tol = 0.001;
    std::shared_ptr<const Carried> carried;  // card 65B: the run's carried state before this step (null: none)
    // Card FORMUSE: the run is on a real base (a SubD base made NURBS, or a shape with named loops): the base's form is
    // kept and its named loops (on its surface, before the language) are there for the moves to follow.
    bool onBase = false;
    const std::vector<BaseLoop>* loops = nullptr;
};

// A translated operation. Calls use the core intent vocabulary (core/Intents.h IntentStep) plus {"intent", {...}}: a
// core intent (op and its arguments) expanded and run stage by stage. "$N" names call N's new objects (from 1, within
// this operation), "$target" the shape's id.
struct MoveExpansion {
    std::vector<IntentStep> calls;
    std::string summary;  // a short line for the undo step and the answer ("fillet tier 1 R7 on 4 vertical edges")
    std::string gap;      // cannot be translated: what is missing (goes into _gaps)
    std::string skip;     // nothing to do on this shape (no such edges, no flat face for an optional step): a note
    std::vector<std::string> notes;
    double sizeUsed = 0;  // the size share it used (a retry at 0.6 of it starts from here)
    // Card 61C: the shape after the step, made in core when no command makes it yet (slices stacked, a standing band,
    // blocks, a lattice, plates, a crumpled skin); then `calls` is empty and the answer says it was made in core.
    std::shared_ptr<const ON_Geometry> built;
    // Card 65B: the carried state after the step. Set with no calls and nothing built, the step is done on the state
    // alone (the shape stays as it was).
    std::shared_ptr<const Carried> carriedAfter;
};

using MoveTranslator = std::function<MoveExpansion(const MoveContext&)>;

struct MoveKind {
    std::string op;
    std::string what;     // what it does, for describe_style kind=form name=moves
    std::string whatZh;
    bool made = true;     // false: listed in the format, not made yet (always a gap, with `missing`)
    std::string missing;  // what it needs that is not there yet
    MoveTranslator translate;
    bool retrySmaller = false;  // when the kernel cannot make it: tried again with "size" at 0.6 (twice at most)
    bool keepsOnePiece = false; // a cut: of the pieces it makes, the biggest is the shape (any other move that falls apart fails)
    // Card 61C: the result is several pieces by design (a stack of copies, blocks, strings, a net of lines): the target (when
    // still there) and every new solid or surface are kept together as one polysurface of several pieces.
    bool manyPieces = false;
    // Card 65B: an architectural style move (core/arch/StyleMoves.h): left out of the form languages' list (movesText).
    bool arch = false;
};
// Card 65B adds its moves here; a kind registered again under the same op replaces the earlier one.
void registerMove(MoveKind kind);
const MoveKind* moveKind(const std::string& op);
std::vector<const MoveKind*> moveKinds();
// The moves as text (describe_style kind=form name=moves).
std::string movesText();
// Card 61C (FormMovesSculpt.cpp): the sculpture moves, added to the table when it is first made (they replace the
// listed-but-not-made slice_stack, stack, fold_plate, bridge and grow).
void addSculptMoves(std::vector<MoveKind>& kinds);

// ---- running

struct StepOutcome {
    int index = 0;            // from 1
    std::string op, name;     // the operation and the name given to it ("" when none)
    std::string status;       // done, gap, skipped, failed
    std::string summary;      // what it did, or tried
    std::string why;          // gap: what is missing; failed: what the command said; skipped: why nothing to do
    std::vector<std::string> calls;   // the calls run, as an AI would make them ("run_command FilletEdge Radius=7")
    std::vector<std::string> notes;
    std::shared_ptr<const ON_Geometry> geometry;  // the shape after this step (as before it when not done)
    bool optional = false;
    double seconds = 0;  // card 58E: how long the step took (its tries together); the report says it from 2 s up
};

struct RunOptions {
    int upTo = -1;           // run only steps 1..upTo (-1: all)
    Json params;             // laid over the operations: {"2": {"size": 0.2}, "groove": {"count": 2}} (index from 1 or name)
    double tol = 0.001;      // the model's absolute tolerance
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters;
    double stepSeconds = 25;   // each operation gives up after this long, its tries together (the kernel's loops look at it); 0: none
    double totalSeconds = 70;  // the whole run: steps after it are not run (said so); 0: no limit
    // Card 61E: a run off the UI thread. `cancel` turning true stops it (the step under way gives up through the
    // kernel's interrupt checks, no later step runs; MovesRun::cancelled says so); `progress` is called before each step
    // (its number from 1, the steps, the operation) on the run's own thread.
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(int step, int steps, const std::string& op)> progress;
    // Card 65B: the state carried from the start (MoveContext::carried); the run's last is MovesRun::carried.
    std::shared_ptr<const Carried> carried;
    // Card FORMUSE: a real base. `loops` its named loops (core/FormBase.h baseLoopsOf); `base` 1 the shape is a base
    // whatever it is, 0 never, -1 (default) when it is a SubD or has loops. On a base: a SubD is made NURBS first (said
    // in MovesRun::notes), the moves that remake the big form (proportion, body) are skipped saying so (the base sets
    // it: likeness first), and grooves follow its named loops.
    std::vector<BaseLoop> loops;
    int base = -1;
    // Card FORMUSE: a SectionCage base's spec (its user text "SectionCage"): the language's fillet and chamfer tiers are
    // then made on the SubD itself as tight pairs at the base's crisp structure lines (the cage made again with
    // :tight=R), before it is made NURBS; without it they work on the NURBS form's sharp edges as on any polysurface.
    std::string cageSpec;
    // Card FORMFIX: a SubD base is made NURBS with its smooth patches merged (ToNURBS Merge=Yes); false: a patch a quad
    // as before (for comparing).
    bool mergeBase = true;
};

struct MovesRun {
    std::vector<StepOutcome> steps;
    Json gaps = Json::array();   // [{"step": 3, "op": "slice_stack", "missing": "..."}]: gaps and failures
    std::shared_ptr<const ON_Geometry> result;  // the shape after the last step run
    std::string error;           // nothing could run (no shape, the ops unreadable)
    bool cancelled = false;      // card 61E: stopped by RunOptions::cancel (the steps after it not run)
    std::shared_ptr<const Carried> carried;  // card 65B: the carried state after the last step done
    bool onBase = false;                     // card FORMUSE: run on a real base (RunOptions::base)
    std::vector<std::string> notes;          // card FORMUSE: about the whole run (a SubD base made NURBS first ...)
    int done() const;
    // The answer: one line a step (done / gap / skipped / failed, what, the calls), then the gaps.
    std::string report(bool withCalls = true) const;
};

// The operations a style asks for (sequence.ops; a JSON list may be given as the style's "ops" too), with `params` laid
// over them. False with why when they are not a list of operations or a param names no step.
bool opsOf(const Json& style, const Json& params, Json& ops, std::string& why);

// Runs the operations on a copy of `shape` (a closed polysurface, an extrusion; other kinds are taken as they are and
// most operations then say they need a polysurface).
MovesRun runMoves(const ON_Geometry& shape, const Json& ops, const Json& style, const RunOptions& options);

// ---- into a document: one undo step an operation

struct ApplyResult {
    MovesRun run;
    ObjectId result = 0;      // the object holding the result
    int undoSteps = 0;        // undo steps made
    std::string why;          // nothing applied
    // Card FORMUSE: on a base (MovesRun::onBase): the result's likeness to the base, its named loops kept, as lines for
    // the answer (a likeness drop over kLikenessDropAllowed said); empty otherwise.
    std::string baseText;
    BaseLikeness likeness;
};
// The form language's run on object `source`. The result is a new object (named after the language, coloured by
// surface.colour, carrying a record of the run: style, mix, params, steps, source); the source is hidden unless
// keepSource. When `source` already is such a result, the run is made again from its recorded source with these
// settings (style, params, steps) and replaces it. Each operation is its own undo step ("FormStyle 2/5: fillet ..."),
// the first one adding the result; steps that did nothing are not steps. Call with no undo step open, or with the
// step the command began (it is used for the first operation).
struct ApplyOptions {
    std::string styleText;   // the style as given (a name, or JSON text), recorded for a re-run
    std::string mixText;
    bool keepSource = false;
    std::string undoPrefix;  // before each undo step's name ("[AI] " through MCP)
    RunOptions run;
    // Card 61E: the run made already (off the UI thread, on shapeToRun's shape): applied as it is, not run again.
    const MovesRun* precomputed = nullptr;
};
ApplyResult applyToDocument(Document& doc, ObjectId source, const Json& style, const ApplyOptions& options);
// When options.run.loops is empty and the source (or the recorded source) is a SectionCage base, its named loops are
// read off it (card FORMUSE); the result carries the loops kept as user text form.loops.
// Card 61E: the shape applyToDocument runs on for `source` (its recorded source when it is a result of an earlier run);
// null, with why, when there is none.
std::shared_ptr<const ON_Geometry> shapeToRun(const Document& doc, ObjectId source, std::string& why);

// The run record on a result object (FormStyle's re-run reads it); false when the object has none.
struct RunRecord {
    std::string style, mix;
    Json params = Json::object();
    int steps = -1;
    ON_UUID source = ON_nil_uuid;
};
bool runRecordOf(const Document& doc, ObjectId id, RunRecord& out);
extern const char* const kRunRecordKey;  // the user text key ("dn.form_style")

}  // namespace dn::form
