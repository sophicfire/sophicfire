// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Construction history (docs/commands/history.md). A command that records history leaves on each object it made (a
// child) what it was made from (its parents, by their lasting ids) and with which options. Whenever a parent changes
// (its points dragged, moved, edited) the children are made again from the parents as they now are and replace their old
// geometry, keeping their ids, layers, colours and names. The record rides on the child's geometry as DNURBS's own user
// data, so undo keeps it and the .3dm file saves it (Rhino keeps the geometry and ignores the record).

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;
using ObjectId = std::uint64_t;

// What a child was made from. `parents` in the command's own order; `values`, `points` and `numbers` are the command's
// options as it needs them to make the result again. One command run makes one or more children: they share `run` and
// each has its `slot` (its place among what the run makes).
struct HistoryRecord {
    std::string command;
    std::vector<ON_UUID> parents;
    std::map<std::string, double> values;
    std::map<std::string, ON_3dPoint> points;  // directions kept as points too
    std::vector<double> numbers;
    ON_UUID run = ON_nil_uuid;
    ON_UUID child = ON_nil_uuid;  // the object it belongs to (a copy of the object, with a new id, has no history)
    int slot = 0;

    double value(const std::string& key, double fallback = 0) const
    {
        auto it = values.find(key);
        return it == values.end() ? fallback : it->second;
    }
    ON_3dPoint point(const std::string& key, const ON_3dPoint& fallback = ON_3dPoint::UnsetPoint) const
    {
        auto it = points.find(key);
        return it == points.end() ? fallback : it->second;
    }
};

// The History command's settings and the status bar's Record History button (kept while the program runs).
struct HistorySettings {
    bool record = false;        // the button pressed: the next command that can record history does, then it lets go
    bool always = false;        // the button's right click: every such command records
    bool update = true;         // children follow their parents' changes
    bool lock = false;          // children cannot be changed on their own
    bool brokenWarning = true;  // say so when a child's history is broken
};
HistorySettings& historySettings();
// Whether a command finishing now should record its history.
bool historyRecording();
// Called when a command finishes: a pressed (not Always) button lets go once a command recorded history.
void historyCommandEnded();
// Called when the settings change (the window shows the button's state).
void setHistorySettingsChanged(std::function<void()> cb);
void historySettingsChanged();

// Makes a command's results again from its parents' geometry (in the record's order). One entry per slot (null where
// that slot could not be made); empty with `why` set when nothing could be.
using HistoryBuild = std::function<std::vector<std::unique_ptr<ON_Geometry>>(
    const HistoryRecord& record, const std::vector<const ON_Geometry*>& parents, double tolerance, std::string& why)>;
bool registerHistoryBuild(const char* command, HistoryBuild build);
// Card 77J (71F): while a build runs for an update, the model whose children it makes again (null otherwise, and when
// it runs outside an update): a build reading other objects of the model (a node tool's Pick from Model by name or layer)
// finds them there.
const Document* historyModel();
bool canRecordHistory(const std::string& command);
std::vector<std::string> historyCommands();

// After a command added its results (`made`, in slot order): when history is recorded, each gets the record (with its
// slot). `parents` are objects of the document. Not recorded when a parent is one of the results. The number recorded.
// Card 71F: `always` records it whatever the Record History button says (a node tool run with Live=Yes).
int recordHistory(Document& doc, const std::vector<ObjectId>& made, const std::vector<ObjectId>& parents, HistoryRecord record,
                  bool always = false);

// The record an object carries (null when none, or when it belongs to another object: a copy).
const HistoryRecord* historyOf(const Object& o);
// Whether the object has history (is a child) / is a parent of a child that is still there.
bool hasHistory(const Object& o);
bool isHistoryParent(const Document& doc, const Object& o);
// SelObjectsWithHistory, SelChildren, SelParents: shown, selectable objects, in document order.
std::vector<ObjectId> objectsWithHistory(const Document& doc);
std::vector<ObjectId> childrenOf(const Document& doc, const std::vector<ObjectId>& ids);
std::vector<ObjectId> parentsOf(const Document& doc, const std::vector<ObjectId>& ids);
// HistoryPurge: the objects' history taken off (their own records, and their children's records); geometry unchanged.
// The number of children that lost their history.
int purgeHistory(Document& doc, const std::vector<ObjectId>& ids);
// HistoryUpdate: the children among `ids` made again from their parents now. The number updated; `why` says what failed.
int updateHistory(Document& doc, const std::vector<ObjectId>& ids, std::string* why = nullptr);

// Batch 32C (docs/commands/ai_native_features.md, MCP's set_history_value): one of a child's values (HistoryRecord::values,
// get_object's made_by.history.values) changed, and the children of that run made again with it. The number made
// again; 0 with `why` when the object has no history, no such value, or could not be made.
int setHistoryValue(Document& doc, ObjectId id, const std::string& key, double value, std::string* why = nullptr);
// Card TOOL-IF (docs/commands/tool_interface.md): the same with the record changed by `change` (several values, a text
// kept in a key, a point): every child of the object's run is made again from the changed record. `change` may refuse
// (false and its reason). The number made again; 0 with `why`.
int editHistory(Document& doc, ObjectId id, const std::function<bool(HistoryRecord&, std::string&)>& change, std::string* why = nullptr);

// Card 47C: the record `from` carries put on `to` (a child made again outside history, by a step end hook, keeps its
// record), with `values` changed where given. False when `from` carries none.
bool carryHistory(ON_Geometry& to, const ON_Geometry& from, const std::map<std::string, double>& values = {});

// For drawing a drag live: the children (and their children) of the objects in `changed` made from the changed
// geometry. Nothing when Update is off.
std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> historyFollowing(
    const Document& doc, const std::map<ObjectId, std::shared_ptr<const ON_Geometry>>& changed);
// Live updates on big models at most ten times a second: whether to work the children out again now (`nowMs`, a
// steady clock), told how long the last time took.
class HistoryThrottle {
public:
    bool due(double nowMs) const;
    void done(double nowMs, double tookMs)
    {
        m_last = nowMs;
        m_took = tookMs;
    }
    void reset() { m_last = -1e300; }

private:
    double m_last = -1e300, m_took = 0;
};

// Messages for the command line (a child's history broken, a child that could not be made again).
void setHistoryMessages(std::function<void(const std::string&)> say);

// Called by Document at the end of an undo step, before it is closed: what changed in it. `before` is each object's
// geometry before the step (for objects that existed before it), `removed` whether it is gone now.
struct HistoryStepChange {
    ObjectId id = 0;
    ON_UUID uuid = ON_nil_uuid;
    std::shared_ptr<const ON_Geometry> before;
    bool removed = false;
};
void historyStepEnd(Document& doc, const std::vector<HistoryStepChange>& changes);
// Called by Document when an undo step is given up.
void historyStepCancelled();

// Card 35A (docs/commands/arch_objects_semantics.md): hooks run by Document at the end of every undo step that changed
// something, after construction history, inside the step (architecture objects follow what they hang on); and a line
// they give for the command line (said as history's messages are).
using StepEndHook = std::function<void(Document&)>;
// They run in this order, whatever order the linker put the files in (it differs between systems): a Sketch solid stored
// again loses its record of its openings, which Placement then writes again.
enum class StepPass { First, DesignOptions, Generators, LiveParams, Pattern, Sketch, TraceryDesign, TraceryPattern, TracerySolid, Architecture, Placement };
bool addStepEndHook(StepEndHook hook, StepPass pass = StepPass::First);
void runStepEndHooks(Document& doc);
// Card 77J (62C): hooks run by Document after an undo or a redo (outside any step): what lives outside the model's undo
// follows it (the node graph's sliders driven by parameters).
bool addUndoRedoHook(StepEndHook hook);
void runUndoRedoHooks(Document& doc);
void stepMessage(const std::string& line);
// Card 50B: a change DNURBS makes to a child itself in the open step (a host's openings cut again into its form) is not
// a change on its own: the child keeps its history and still follows its parents.
void historyKeep(ObjectId id);
// The same told from the geometry itself: a child whose new geometry passes the test keeps its history.
void setHistoryKeepTest(std::function<bool(const ON_Geometry&)> test);
std::function<bool(const ON_Geometry&)>& keepTestFn();

}  // namespace dn

// A command's history build made known from its own file: `DN_HISTORY("Loft", loftAgain)`.
#define DN_HISTORY_JOIN2(a, b) a##b
#define DN_HISTORY_JOIN(a, b) DN_HISTORY_JOIN2(a, b)
#define DN_HISTORY(NAME, FN)                                                                                           \
    namespace {                                                                                                        \
    [[maybe_unused]] const bool DN_HISTORY_JOIN(dnHistoryRegistered, __LINE__) = ::dn::registerHistoryBuild(NAME, FN); \
    }
