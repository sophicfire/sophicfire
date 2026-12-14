// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71D (docs/commands/batch71_blender_unreal.md, "71D 操作即命令"): every action the user takes, written as a line
// of the command line, so it can be copied, run again (a macro, a Python script) and read by an AI client
// (get_history kind=actions).
//
// What is recorded and how:
//   - a command the runner runs (a toolbar button, a menu, the command line, a macro line): its name, the options typed
//     with it, and each input as a word: a point x,y,z, typed text, Enter; objects picked at a "select objects" prompt as
//     #3+#5; a curve picked as #3@x,y,z; an edge or a face as #3/e2@x,y,z, #3/f0@x,y,z (a box of them #3/e1+#3/e4).
//     The runner reads those words back (pickWord below), so the line runs again as it was done;
//   - the selection a command or a drag works on: SelNone, SelID #n (or SelName "name") lines before it, only when the
//     selection differs from what the lines so far leave selected;
//   - a gumball drag or typed value: Move / Copy, Rotate3D, Scale / Scale1D with its points (gumballLines);
//   - changes made outside commands (the Layers and Properties panels, the modifier panel, MCP tools): what changed since
//     the last look (flush): a layer's colour, on, lock, current, name, a new or deleted layer as -Layer; an object's
//     name, colour, layer as SetObjectName, SetObjectColor, ChangeLayer; a modifier stack as AddModifier / EditModifiers /
//     CollapseModifiers;
//   - whatever has no command form yet: a note line ("# note: ..."), which no player ever runs.
//
// No Qt. The window (MainWindowActions.cpp) wires the recorder to the runner, the gumball, the panels and the node editor.

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Command.h"

namespace dn {

class Document;
struct ModifierStack;
using ObjectId = std::uint64_t;

struct ActionLine {
    std::string text;  // a command line as typed; for a note, its words (without "# note: ")
    bool note = false;
    bool byAi = false;   // made by an AI client through MCP (shown "[AI] ")
    std::string source;  // command, menu, selection, gumball, layers, properties, modifiers, nodes, edit
    unsigned long number = 0;  // 1, 2, 3 ... in the session (lines dropped from the front keep theirs)
    // As a macro (ReadCommandFile) line: the text, or "# note: ..." (a comment: never run).
    std::string macroLine() const;
    // As shown in the history window and given to MCP: "[AI] " before an AI client's line.
    std::string shown() const;
};

// ---- words ------------------------------------------------------------------------------------------------------------
// A point as typed (x,y,z; enough digits to come back the same).
std::string actionPointWord(const ON_3dPoint& p);
// A number as typed (no trailing zeros).
std::string actionNumberWord(double v);
// Text as a macro word: quoted when it has a space (or is empty).
std::string actionTextWord(const std::string& text);
// Objects at a "select objects" prompt: "#3+#5"; "#none" for none.
std::string actionIdsWord(const std::vector<ObjectId>& ids);

// A word typed at a prompt that names objects or parts (pickWord): what it gives the command.
struct PickWord {
    bool select = false;               // set the selection to `ids` (a "select objects" prompt)
    std::vector<ObjectId> ids;
    std::optional<Input> input;        // a curve, edge, face, or box of edges / faces picked
    std::optional<std::vector<SubDPart>> parts;  // card CAGE: SubD parts to pick (a prompt collecting them: Crease ...)
    std::string error;                 // a word of this form that does not fit (a missing object ...)
};
// Reads "#3+#5", "#none", "#3@x,y,z", "#3/e2@x,y,z", "#3/f0@x,y,z", "#3/e1+#3/e4" (and /f) when the prompt asks for that
// kind of thing; nothing for any other word or prompt (the word then goes to the command as typed).
std::optional<PickWord> pickWord(const std::string& word, const Prompt& prompt, const Document& doc);

// Card CAGE: a command that knows a better line for itself than the words it was given (its data written out whole, with
// no spaces or quotes, where it was given a file, JSON or picked curves) says so while it runs; the recorder writes that
// line instead when the command ends. Cleared when the command ends.
void setActionLine(const std::string& line);
std::string takeActionLine();

// A SubD's picked parts (Document::subdParts) as one word: "#3/e5+#3/e9+#3/v2+#3/f0", numbered as list_edges,
// list_vertices and list_faces number them. Empty when none.
std::string subdPartsWord(const Document& doc);
// That word read back: the parts it names (empty with `why` when it does not read or names parts not there). Card
// CODEGEN2: the lasting forms below are read too.
std::vector<SubDPart> subdPartsOfWord(const std::string& word, const Document& doc, std::string& why);

// Card CODEGEN2 (docs/commands/code_generators.md): parts in words that last when the object is made again with another
// topology (a generator run again with more stations), for the steps kept after a generator's run:
//   #5/loop:shoulder           every edge of a SectionCage named loop (its user text cage.loop.NAME), as the object now
//                              has them;
//   #5/loop:shoulder:0.25-0.5  the part of that loop's line between those shares of its length (edges in order along it);
//   #5/e12~0.31,0.5,0.92       edge 12 found again by where it was on the object (its middle as shares of the control
//                              net's box): edge 12 itself when it is still there, else the one edge clearly nearest that
//                              place; none near, or two about as near: refused ("edge e12 no longer exists after the
//                              change ..."), never another edge by its old number (also f faces, v vertices);
//   #5/e:side.north|top        a polysurface's edge (f: a face) by its lasting name (core/PartNames.h).
// The picked SubD parts (Document::subdParts) in these words: named loops whole or in part, the rest by place.
std::string lastingSubDPartsWord(const Document& doc);
// A polysurface's edge ('e') or face ('f') by its lasting name ("#5/e:side.north|top"); empty when it has none.
std::string lastingPartWord(const Document& doc, ObjectId id, char kind, int index);

// A mesh or SubD written out as a MeshFromData line (Vertices=x,y,z;... Faces=0,1,2,3;... SubD=Yes Creases=a-b;...
// Corners=i;...), which makes it again. Empty for other geometry or one too big for a line (over 20000 points).
std::string meshFromDataLine(const ON_Geometry& g);

// ---- whole texts ------------------------------------------------------------------------------------------------------
// As a command file (ReadCommandFile, the Macros panel): one line each, notes as comments.
std::string actionsMacroText(const std::vector<ActionLine>& lines);
// As a Python script for the Script Editor (batch 20): dnurbs.command(...) per line, notes as comments.
std::string actionsPythonText(const std::vector<ActionLine>& lines);
// The command lines a Python script made by actionsPythonText runs (tests: both forms run the same lines).
std::vector<std::string> actionsFromPython(const std::string& script);

// ---- the gumball ------------------------------------------------------------------------------------------------------
// A drag (or a typed value) of the gumball whose frame is `frame`, as command lines on the selection: Move / Copy for a
// move, Rotate3D for a turn, Scale (all axes the same) or Scale1D per axis for a scale. Empty when the transform is none
// of these (the caller notes it).
std::vector<std::string> gumballLines(const ON_Plane& frame, const ON_Xform& xf, bool copy);

// ---- the recorder -----------------------------------------------------------------------------------------------------
class ActionRecorder {
public:
    explicit ActionRecorder(Document& doc);
    ~ActionRecorder();
    ActionRecorder(const ActionRecorder&) = delete;
    ActionRecorder& operator=(const ActionRecorder&) = delete;

    // Whether what happens now is an AI client's (the window: MCP request under way, a plan, a command the AI started).
    void setByAi(std::function<bool()> f) { m_byAi = std::move(f); }
    // Told each new line (the history window's page).
    void setOnLine(std::function<void(const ActionLine&)> f) { m_onLine = std::move(f); }
    // The lines kept (the latest kMaxLines), oldest first.
    static constexpr size_t kMaxLines = 5000;
    const std::deque<ActionLine>& lines() const { return m_lines; }
    std::vector<ActionLine> lastLines(size_t n) const;
    unsigned long total() const { return m_number; }
    void clear();

    // ---- the runner (CommandRunner::setActionTap)
    void commandStarted(const std::string& name, const std::string& args, const std::vector<std::pair<std::string, std::string>>& held);
    void commandInput(const Input& in, const Prompt& prompt);
    void commandEnded(const std::string& name, bool finished);
    bool inCommand() const { return bool(m_run); }

    // ---- the window's own actions
    // A gumball drag (or typed value) about to be applied to the selection.
    void gumball(const ON_Plane& frame, const ON_Xform& xf, bool copy);
    // A command the window carries out itself (a view, a panel, a file), as typed.
    void windowCommand(const std::string& line);
    // A line made elsewhere (the node editor's NodeSet), with the source it came from.
    void add(const std::string& text, const std::string& source);
    // A note: something done that has no command form yet.
    void note(const std::string& text, const std::string& source);

    // ---- changes made outside commands
    // What changed since the last look (layers, objects' names, colours and layers, modifier stacks) as lines; a change
    // with no command form as a note (the undo step's name). Nothing while held or while a command runs.
    void flush();
    // Takes the document as it is now (after a command, an explicit action, a file opened), without lines.
    void resync();
    // An explicit action (the gumball) about to change the document: earlier changes are flushed, and the document's
    // changes are not looked at until endExplicit (which takes the document as it then is).
    void beginExplicit();
    void endExplicit();

    // Card CAGE2 (4): a plan previewed (dry_run) or rolled back is not in the actions: its lines are taken back to where
    // the plan began, and the document taken as it is again (restored). Without this a dry run followed by the run logged
    // every step twice (applied once).
    struct Mark {
        unsigned long number = 0;
        std::vector<ObjectId> sel;
        bool selKnown = true;
    };
    Mark mark() const { return {m_number, m_replaySel, m_replaySelKnown}; }
    // The lines after `m` dropped (the ones still kept), the numbering going on from it; returns how many went.
    size_t takeBack(const Mark& m);

private:
    struct Run;
    struct Seen;
    void push(ActionLine line);
    // The lines that select `want` (SelNone, SelID #n, or SelName when `byName` and it is one object with a name of its
    // own); none when the lines so far leave it selected.
    std::vector<std::string> selectionLines(const std::vector<ObjectId>& want, bool byName) const;
    void pushSelection(const std::vector<std::string>& lines, const std::vector<ObjectId>& want, bool byAi);
    void syncSelection(const std::vector<ObjectId>& want, bool byName);
    std::vector<ObjectId> selectionNow() const;
    bool ai() const { return m_byAi && m_byAi(); }
    std::unique_ptr<Seen> look() const;
    void stackLines(ObjectId id, const ModifierStack* before, const ModifierStack* after, std::vector<std::string>& out) const;

    Document& m_doc;
    std::function<bool()> m_byAi;
    std::function<void(const ActionLine&)> m_onLine;
    std::deque<ActionLine> m_lines;
    unsigned long m_number = 0;
    std::unique_ptr<Run> m_run;
    std::unique_ptr<Seen> m_seen;
    std::vector<ObjectId> m_replaySel;  // what the lines so far leave selected
    bool m_replaySelKnown = true;
    int m_held = 0;
};

}  // namespace dn
