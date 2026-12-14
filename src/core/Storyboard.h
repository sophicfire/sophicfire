// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39X2 (docs/commands/batch39_plan.md, "39X2 建模思路面板"): the modeling-strategy storyboard kept with the model.
// It gives the AI the modeling logic: the steps in order (frames), each with a sentence, a method and its lines drawn on
// the reference image, like a film's storyboard. Either the AI drafts it and the user confirms (or adjusts first), or
// the user drafts and hands it to the AI, which completes it.
//
// Lines carry no kind the user picks: a closed line (clicked back to its start) is a face, an open one a direction (it
// grows from its first point to its last), and line ends dragged together are joined (a merge point). The meaning
// comes from the shape and the frame's sentence; the AI reads it. Points are in the reference image's pixels (from its
// top left). The strategy part is card 39X's format (kind, symmetry, strategy {approach, why, steps, source}); the
// frames' titles are its steps.
//
// Kept as the document text kStoryboardKey (JSON), not as model objects. The window (src/StrategyBoard.*) and MCP's
// storyboard tool (src/McpStoryboard.*) read and write it.

#include <deque>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/Json.h"

class ONX_Model;

namespace dn {
using ObjectId = std::uint64_t;
class Document;
struct Object;
using Objects = std::deque<Object>;  // core/Document.h
struct FrameCheckpoint;
}  // namespace dn

namespace dn::board {

inline constexpr const char* kStoryboardKey = "DNURBS.Storyboard";

struct Pt {
    double x = 0, y = 0;
};

struct Line {
    std::string id;  // "l1", "l2" ... (kept when edited)
    int frame = 0;   // the frame it belongs to
    int image = 0;   // which reference image
    bool closed = false;
    bool curve = true;  // a smooth curve through its points; false: a polyline
    std::vector<Pt> points;
    std::string source = "ai";  // "ai" or "user"
    std::string kind;           // optional, the AI's own reading ("seat", "leg"): never asked of the user
};

// Two line ends joined (snapped together): a merge point.
struct Join {
    std::string a, b;  // line ids
    int aEnd = 1, bEnd = 1;  // 0 its first point, 1 its last
};

struct Frame {
    std::string title;    // the strategy's step
    std::string does;     // what it does, a sentence
    std::string method;   // a method (command family)
    std::string targets;  // what it works on, in words
    std::string source = "ai";
    std::string note;  // the AI's remark on a user's frame (it does not change the user's frame)
    bool built = false;   // run, with its result shot
    bool stale = false;   // changed (or an earlier frame changed) after it was built
    std::string result;   // the result shot: PNG, base64 (the window's side makes it)
};

// What waits on whom. draft: the AI drew it, the user is to confirm; confirmed: the AI may build; handed_over: the user
// drew and asks the AI to complete it; run_to: the user asks for the frames up to run_to built again; building, done:
// the AI says so.
struct Board {
    std::string kind, symmetry, approach, why;
    std::string source = "ai";
    std::vector<std::string> images;
    std::vector<Frame> frames;
    std::vector<Line> lines;
    std::vector<Join> joins;
    std::string state = "empty";
    int runTo = -1;
    bool buildWithoutConfirm = false;
    json::Value camera;   // the view the result shots are taken from (set by the first one), an object or null
    int revision = 0;     // every change
    bool userChanged = false;  // the user changed something since the AI last wrote it
    std::vector<std::string> userChanges;  // what, in words, since the AI last wrote it
    // Card 39X3: Sophicfire put the model back to the state after this frame (-1: before the first frame) for the frames
    // after it to be built again; kNotRewound when it did not. Cleared by the next frame_done.
    static constexpr int kNotRewound = -2;
    int rewoundTo = kNotRewound;
    int rewoundObjects = 0;  // how many objects that changed
    bool rewoundLayers = false, rewoundViews = false;  // card 39X4: the layer table, the named views put back too
};

const std::vector<std::string>& states();

// The JSON kept with the model; with results=false a shot is only "result": true.
json::Value boardJson(const Board& b, bool results = true);
// Reads it back; nothing (and why) when it is not a board. Unknown keys are let through (a later version's).
std::optional<Board> readBoard(const json::Value& v, std::string* why);
// Card 39X's strategy from the board: {approach, why, steps: [titles], source}.
json::Value strategyJson(const Board& b);

// A line is closed when its last click comes back to its first point (within tolerance, image pixels): the last
// point is dropped and it is marked closed. True when it closed.
bool closeIfBack(Line& l, double tolerance);
// Snaps line `id`'s end (0 first, 1 last) onto the nearest other open line's end within tolerance, joining them; true
// when it snapped. The joins of a moved end are found again.
bool snapEnd(Board& b, const std::string& id, int end, double tolerance);
// The joins whose two ends are no longer together (within tolerance) are dropped.
void dropBrokenJoins(Board& b, double tolerance);
// Where a join is (the a end's point).
std::optional<Pt> joinPoint(const Board& b, const Join& j);
const Line* lineById(const Board& b, const std::string& id);
std::string newLineId(const Board& b);

// The user changed frame i (its text, method or lines): it and every frame after it that was built are stale.
void markChanged(Board& b, int frame, const std::string& what);
// Run up to `target`: the first frame to build again (the first not built or stale up to it), or -1 when all are built
// and current.
int firstToRun(const Board& b, int target);

// The AI's write: its frames and lines replace its own; a user's frame keeps its title, sentence and lines (the AI's
// method and targets fill only what is empty, and its remark goes to note); lines the user drew stay. A frame the user
// added after the AI's frames stays too. Says what was kept in `kept`.
Board mergeAiWrite(const Board& current, const Board& incoming, std::vector<std::string>* kept);

// Card 39X3: the frame to put the model back to before frames are built again: the frame before firstToRun(b, target)
// (-1: before the first frame), when a frame from there on was built (the model holds its result); kNotRewound when
// nothing built needs taking back.
int rewindFrame(const Board& b, int target);

// Card 39X3: the model's objects put back as they were in `snapshot` (taken with doc.objects() after a frame was built):
// objects not in it, or changed since, removed; its objects missing or changed added again with their ids. Part of the
// open undo step (the caller opens one). How many objects changed.
int rewindObjects(Document& doc, const Objects& snapshot);
// Whether an object is as it was in a snapshot (the same geometry, layer, state, name and colour).
bool sameObject(const Object& a, const Object& b);

// ---- Card 42D (batch42_plan.md, item 2): what a frame changed, and the frames after an edited one played again.
struct FrameChange {
    std::vector<ObjectId> added, changed, removed;  // against the frame before
    std::vector<std::string> warnings;               // e.g. a solid added that overlaps another: a cutter a Boolean left?
};
// `before` the model before the frame (the checkpoint of the frame before, or empty), `after` the model now.
FrameChange frameChange(const Objects& before, const Objects& after, double tol);
// "added 2 (9 solid 62 x 13 x 14, 10 point), changed 1 (8), removed 1 (6)" in model units; "nothing changed" when so.
std::string frameChangeText(const FrameChange& c, const Objects& after);
// Frame `after`'s change against `before` played onto the model as it is now (objects it added or changed put in with
// their ids, those it removed taken out). Refused (nothing changed, `why` names the object) when an object the frame
// changed or removed is not in the model as it was in `before`: the edit of an earlier frame touched it, so the frame
// is to be built again by hand. Part of the open undo step. How many objects changed in `changed`.
bool replayFrame(Document& doc, const Objects& before, const Objects& after, std::string* why, int* changed = nullptr);

// ---- Card 39X4 (batch39_plan.md, "39X4 分镜的存档进文件、跟着撤销"): checkpoints in the file and with undo.
// The checkpoint after frame `frame` (-1: before the first) is the model's objects, layer table and named views; it is
// kept in the document (Document::frameCheckpoints) as part of the open undo step, so undoing a frame_done takes it away.
FrameCheckpoint checkpointNow(const Document& doc);
void keepCheckpoint(Document& doc, int frame);
// The model put back as it was in the checkpoint: objects as rewindObjects, then the layer table (names, colours, on,
// locked, the current layer) and the named views. Part of the open undo step. How many objects changed; `layers` and
// `views` say whether the layer table and the named views changed.
int rewindModel(Document& doc, const FrameCheckpoint& cp, bool* layers = nullptr, bool* views = nullptr);

// In the 3dm file: the document user string kCheckpointsKey (DNURBS's own, Rhino keeps it unread). Only what the saved
// model does not hold is stored: an object still in the model as it was is kept as its id only; an object changed or
// deleted since is stored once (geometry and attributes, compressed), however many checkpoints have it. The layer
// tables are a few numbers each; a named view the model still has as it was is kept by name.
inline constexpr const char* kCheckpointsKey = "DNURBS.StoryboardCheckpoints";
// The encoded text ("" with no checkpoints); `stored` how many objects it stores in full.
std::string encodeCheckpoints(const Document& doc, int* stored = nullptr);
// Read back after the model's objects were read: the checkpoints, objects found by their lasting ids; `missing` objects
// the model no longer has (the file changed elsewhere). False with `why` when the text is not checkpoints.
bool decodeCheckpoints(Document& doc, const std::string& text, std::string* why = nullptr, int* missing = nullptr);
void writeCheckpoints(const Document& doc, ONX_Model& model);
void readCheckpoints(Document& doc, const ONX_Model& model);

}  // namespace dn::board
