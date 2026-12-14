// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): modeling logic for MCP clients. A client reading a reference
// image lists its steps by level (relations -> masses -> details -> commands) in plan, runs one level at a time, and
// checks each against the image: the image put in a viewport (reference_image), the camera matched (set_camera, or
// reference_image op=camera from two vanishing points), and the model's projected proportions measured
// (view_proportions) to compare with the ratios it measured on the image. DNURBS does no image recognition.
//
// Kept apart from McpBridge.cpp (a few hook lines there): the tools' definitions, plan's extra arguments, their calls
// and the instructions paragraph. The window's side is MainWindowMcpReference.cpp; the logic is in the core
// (core/PlanLevels.h, core/ViewProportions.h).

#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <vector>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "core/PlanLevels.h"

namespace dnmcp::logic {

using Ask = std::function<QJsonObject(const QJsonObject&)>;
using CallTool = std::function<QJsonObject(const QString&, const QJsonObject&)>;
using SceneRows = std::function<QHash<qint64, QJsonObject>()>;

// Adds steps, from_level and until_level (and a paragraph on them) to the plan tool in `tools`.
QJsonArray extendPlanTool(QJsonArray tools);
// view_proportions and reference_image.
QJsonArray tools();
// Their paragraph of the instructions said to the client when it connects.
extern const char* const kInstructions;
// describe_tool's example calls: {tool, arguments (JSON), what it does}.
struct Example {
    const char* tool;
    const char* arguments;
    const char* note;
};
const std::vector<Example>& examples();
// view_proportions and reference_image (nothing for other tools).
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

// plan's steps by level, for the bridge's plan call.
class PlanLevels {
public:
    // `record` (card 35L-D): the layered plan is told to the window (control channel "logic"), which keeps it for the
    // eval's judge and says one line in the history.
    // `toolTakes` (card 37D): whether a tool takes an argument of that name; such a key on a call is the call's argument,
    // never a step field ("params" on nodes, "name" on name_object).
    using ToolTakes = std::function<bool(const QString& tool, const QString& key)>;
    explicit PlanLevels(SceneRows rows, Ask record = {}, ToolTakes toolTakes = {})
        : m_rows(std::move(rows)), m_record(std::move(record)), m_toolTakes(std::move(toolTakes)) {}
    // Reads plan's arguments into the ones plan runs (calls flat, step fields taken off); an error's text, or nothing.
    std::optional<QString> read(const QJsonObject& in, QJsonObject& out);
    // Call `call` (0-based) is outside from_level .. until_level: not run.
    bool skips(size_t call) const { return m_plan.layered && !dn::layeredCallRuns(m_plan, call); }
    // For a skipped call: what "$N" gives (its step's product, by name, as the model has it now), and its line.
    std::vector<long long> skippedMade(size_t call);
    QString skippedLine(size_t call) const;
    // "$name" of a step's product, or of an object of that name (name_object), replaced by its id (before plan's own
    // "$N"); card 37D: in every plan, not only one by levels. Card 39B2: inside the step of that name (call `call`,
    // 0-based, before the step has ended and named its product), "$name" is what the step has made so far. Card 39G3:
    // its first new object still there that is not a curve (the body later calls cut or add to), else its first curve;
    // objects of a call with an option not used come last. When the step has made more than one, after() says which.
    QJsonObject resolve(const QJsonObject& args, size_t call);
    // Card 37D: a "$name" left after resolve (no product or object of that name): the error's text, else empty.
    QString unresolved(const QJsonObject& args) const;
    // After call `call` ran: at its step's last call, the step's product (new objects still there) is named after the
    // step when it has no name yet. Card 39G3: only objects the step made get the name (a step that only changed
    // objects names none; "$name" then is the changed object, said so); "$name" is the first product, objects of a call
    // with an option not used (optionUnused) last. The answer's lines.
    QStringList after(size_t call, const std::vector<long long>& made, const std::vector<long long>& changed, const CallTool& callTool);
    // Card 39G3: call `call` (0-based) was answered "option ... was not used": its new objects are named after the step
    // only when the step has nothing else, and its line in after() says so.
    void optionUnused(size_t call, const QString& line) { m_unused[call] = line; }
    // The layered table and what comes next, for the answer's head (empty when the plan has no levels).
    QString text(bool dry, bool failed) const;
    // Card 39X: the structure's strategy (approach, why, numbered big steps, who gave it) as the answer's first lines,
    // so the user reads it at a glance before anything else; empty when the plan has no structure with a strategy.
    QString strategyHead() const;
    // Card 39J3: what each "$name" stands for now (the steps' products and every named object).
    std::map<std::string, long long> names() { return namesNow(); }

    // Card 39L: the plan's structure level (read() took it off the steps and checked it), at the end of the calls:
    // kept with the model by a run (the objects of each part marked, the relations checked, up to 3 inferred parts asked
    // about as callouts unless ask=false); a preview checks it on the preview's model and keeps nothing. With no
    // structure in this plan, a run checks the one kept. The answer's lines (empty: nothing to say).
    QString finishStructure(const Ask& ask, const QJsonObject& args, const std::vector<std::vector<long long>>& made, bool dry, bool failed);

private:
    std::map<std::string, long long> namesNow();
    std::optional<QString> readStructure(QJsonObject& in);
    std::optional<QString> readSteps(const QJsonObject& in, QJsonObject& out);
    std::optional<QJsonObject> m_structure;                 // card 39L: the structure level, as given
    QString m_structureHint;                                // card 39X: a preview by levels with no structure level (a run would be refused)
    // Card 39G3: the step's objects still there in the order made, clean calls' first, not curves before curves.
    std::vector<long long> productsOf(size_t step) const;
    SceneRows m_rows;
    Ask m_record;
    ToolTakes m_toolTakes;
    dn::LayeredPlan m_plan;
    std::vector<std::vector<long long>> m_made, m_changed;  // per step
    std::map<std::string, long long> m_named;               // products named in this plan
    std::map<size_t, QString> m_unused;                     // card 39G3: calls with an option not used
    std::set<long long> m_suspect;                          // card 39G3: objects those calls made
    QString m_inStepNote;                                   // card 39G3: which object an in-step "$name" took
    bool m_ranAny = false;
};

// Card 39B2: after call `call` (0-based; `made` holds every call's new objects so far, this one's last), the objects of
// earlier calls this call deleted (`deleted`: ids gone since the call before) and replaced by new ones (ExtrudeCrv
// DeleteInput=Yes, Rebuild, a Boolean of a call's solid ...): "$N" of those calls follows to what took their place
// (deleted in order, made in order when as many; else the first new one). The answer's line, else empty. Deleted with
// nothing new, "$N" is left on the deleted id, and the call using it says no such object.
QString followReplaced(size_t call, const std::vector<long long>& deleted, std::vector<std::vector<long long>>& made);

// Card 37D: a command that waits for input and makes its object on a later call (InterpCrv's curve on the Enter, Pipe's
// pipe after its radius): "$N" of the call that started it gives that object too, and a run stops when such a command
// is left waiting and the next call does not give it its input.
class PlanWaiting {
public:
    // After call `call` (0-based; `made` holds every call's new objects so far, this one's last), `running` the command
    // waiting now (empty: none). This call's objects are given to the call that started the command when that one made
    // none; the answer's line saying so, else empty.
    QString after(size_t call, const QString& tool, const QString& running, std::vector<std::vector<long long>>& made);
    // After call `n` (from 1): with a command waiting and the next call (`nextTool`, empty: none) not giving it its input,
    // the reason the plan stops; else empty.
    QString stops(const QString& running, const QString& prompt, int n, const QString& nextTool) const;
    // Card 39K-bug: with a command waiting after this call and no later call (`next`, the tools of the calls after it)
    // giving it input (a send_input) before one that would cancel it or the plan's end: it is stuck, the plan stops at
    // this call. The reason (the command, its prompt, what it said on this call `said`, how to fix it), else empty.
    QString stuck(const QString& running, const QString& prompt, const QStringList& next, const QString& said) const;
    // The tools that go on with a waiting command: send_input, select, set_camera and the reading ones.
    static bool continues(const QString& tool);

private:
    int m_open = -1;  // the call (0-based) that started the command waiting now
};

// Card 39J3: `state`'s face_names_lost ({serial, lost: [{serial, id, what, step}]}): a warning line for each newer than
// `since` (the serial before the call).
QStringList lostFaceNameLines(const QJsonObject& lost, qint64 since);
// Card 39J3: the text is the word Enter alone (any case): run_command and send_input text= take it as the key.
inline bool enterWord(const QString& text) { return text.trimmed().compare(QStringLiteral("enter"), Qt::CaseInsensitive) == 0; }
// Card 39J3: what plan's references stand for at the end of its calls: each "$N" (call N's new objects, as followed) and
// each "$name" of an object the plan made or named, with the objects (id, kind, size; or gone). `named`: the names
// (PlanLevels::names), `rows`: the scene now.
QStringList planReferenceLines(const std::vector<std::vector<long long>>& made, const std::map<std::string, long long>& named,
                               const QHash<qint64, QJsonObject>& rows);

// Card 37E: describe_tool intent op=NAME from intent's whole description (describe_tool's JSON for `tool`): that op only,
// its arguments as the schema describes them. Empty with `out` set, else the error.
QString intentOpDescription(const QString& tool, const QJsonObject& described, const QString& op, QJsonObject& out);
// Card 37E: a check result row with its per-seam list (seam_list, stripes_by_seam) cut to its 3 worst; what was cut is
// added to `cut` ("seam_list of object 4: the 3 worst of 72").
QJsonObject seamListShort(QJsonObject row, QStringList& cut);

// ---- Card 39J1 (docs/commands/batch39_plan.md): what a plan assumed, and a guess tried against the image.
// plan's own arguments: assumptions=[{what, value, basis}] checked; dry_run=true read as mode=dry_run (false with no
// mode: an error, not a silent run); overlay= only with a preview. An error's text, else empty.
QString planExtras(QJsonObject& args);
// The assumptions told to the window (kept with the model as document text; a preview's go back with the model) and
// the answer's lines saying them. Call before the plan ends.
QString recordAssumptions(const Ask& ask, const QJsonObject& args, bool dry, bool failed);
// plan mode=dry_run overlay={path, view, camera ...}: the preview's model over the reference image (reference_image
// op=overlay, with its overlap and pieces), taken before the plan ends and everything is put back.
std::optional<QJsonObject> tryOverlay(const CallTool& call, const QJsonObject& args, bool dry, bool failed);
// The plan's answer with the overlay's picture and text after it.
QJsonObject withOverlay(QJsonObject result, const std::optional<QJsonObject>& overlay);
// get_scene's line on the assumptions kept with the model (empty: none).
QString sceneAssumptions(const Ask& ask);

// ---- Card 39L (docs/commands/batch39_plan.md): the part structure kept with the model (McpStructure.h, core/PartStructure.h).
// get_scene's lines on it (empty: none kept).
QString sceneStructure(const Ask& ask);
// relations declared=true: the kept structure's relations checked (what fails, by how much, which objects); nothing for
// other calls.
std::optional<QJsonObject> structureTool(const Ask& ask, const QString& name, const QJsonObject& args);
// check checks=[..., "structure"]: "structure" taken out of req's checks and its text returned (empty: not asked).
QString takeStructureCheck(const Ask& ask, QJsonObject& req);
// After a call that made, changed or removed objects: the check's summary when the structure's objects changed.
QStringList structureChangedLines(const Ask& ask, bool touched);
// The tool schemas: relations' declared, check's "structure", plan's ask and structure.
QJsonArray extendStructureTools(QJsonArray tools);

}  // namespace dnmcp::logic
