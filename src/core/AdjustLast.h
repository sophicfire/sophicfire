// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): change the options of the step just done.
//
// The command runner tells a tap (CommandRunner::RunTap) of every run: its name and options, the selection and
// construction plane it started with, and each input it was given from outside, with the prompt that input answered
// and the selection at that moment. A run that ended with an undo step is kept as the last step until anything else
// changes the document (its revision moves on). Its values are worked out from what was recorded, with no code in the
// commands themselves:
//   - "typed": a number typed at a prompt (its label is the prompt's text, or the option the prompt names), and every
//     option its prompts showed with a value (counts, radii, distances, Yes/No switches, choices);
//   - "picked": objects, edges, faces, curves, clicked or typed points, boxes, Enter: handed back as they were.
// Changing values undoes the step and runs the command again from the same selection and plane with the same picked
// inputs: a changed typed number replaces the recorded one, a changed option is given (Name=Value) at each prompt that
// offers it. The run again is the one undo step (undo once: the model before the command). When the step's results carry
// construction history and every changed value is one of its history values, the values go through History instead
// (setHistoryValue), merged into the command's step. Commands that cannot be run again this way have no values to
// change (rerunRule says why); docs/commands/batch71_blender_unreal.md, "71C 完成", lists them.

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/CommandRunner.h"

namespace dn {

// One input a run was given, with the prompt it answered and the selection then (in selection order).
struct RecordedInput {
    Input input;
    Prompt before;
    std::vector<std::pair<ObjectId, long>> selection;
};

// A run as it was given.
struct RunRecord {
    std::string name, args;
    std::vector<std::pair<std::string, std::string>> held;  // options typed with its name (Name=Value)
    ON_Plane cplane = ON_xy_plane;
    std::vector<std::pair<ObjectId, long>> selection;  // at its start, in selection order
    // Card 71G: edges and faces picked on their own before it started (select_parts, Ctrl+Shift): FilletEdge and
    // ChamferEdge start with them, so a run again needs them back.
    std::vector<std::pair<ObjectId, int>> edgeParts, faceParts;
    std::vector<RecordedInput> inputs;
    size_t undoMark = 0;         // Document::undoCount() before its step
    size_t undoEnd = 0;          // and after
    unsigned long revision = 0;  // the document's revision once it ended
    std::vector<ObjectId> made;  // what it made or changed (Document::lastResult)
    bool history = false;        // its results carry construction history
    std::map<std::string, std::string> viaHistory;  // values changed through History since (key -> value)
    // Card 71F: the options the command said it used (Command::valuesUsed): a node tool run at once on the objects
    // selected first has no prompt that showed them. Run again, they go with its name (Name=Value).
    std::vector<OptionState> values;
};

// A value of the last step that can be changed.
struct AdjustSlot {
    enum class Kind { Answer, Option };
    Kind kind = Kind::Answer;
    std::string key;    // what adjust takes: the option's name, or a name made from the prompt ("NumberInXDirection")
    std::string label;  // the prompt's text or the option's name, as shown
    std::string value;  // as typed or shown
    bool number = false, yesNo = false;
    int input = -1;  // Answer: its index in RunRecord::inputs
    std::vector<std::string> choices;  // card 71F: an option with a fixed list of values (shown as a drop-down)
};

// Whether a command can be run again with its picked inputs handed back: `ok`, else `why` (shown and said through MCP).
struct RerunRule {
    bool ok = false;
    std::string why;
};
RerunRule rerunRule(const std::string& command);
// The commands rerunRule allows (sorted), and those it names as not yet (command, reason).
std::vector<std::string> rerunCommands();
std::vector<std::pair<std::string, std::string>> rerunRefusedCommands();

// The values of a recorded run (typed numbers first, in order, then options).
std::vector<AdjustSlot> adjustSlots(const RunRecord& record);

class AdjustLast : public CommandRunner::RunTap {
public:
    AdjustLast(Document& doc, CommandRunner& runner);
    ~AdjustLast() override;
    AdjustLast(const AdjustLast&) = delete;
    AdjustLast& operator=(const AdjustLast&) = delete;

    // The last step when it can still be adjusted (nothing changed the document since, no command runs, it can be run
    // again); nullptr otherwise, with the reason in why().
    const RunRecord* current() const;
    std::string why() const;
    // Its values (empty when current() is null).
    std::vector<AdjustSlot> values() const;

    struct Result {
        bool ok = false;
        std::string why;               // refused or failed: why (the model is then as it was)
        std::string command;           // the command run again
        bool viaHistory = false;       // the values went through construction history
        std::vector<ObjectId> made;    // what the step made or changed now
        std::vector<std::string> changed;  // "Key: old -> new"
    };
    // Values by key (or label), case-insensitive: the step undone and run again with them (or through History).
    Result adjust(const std::vector<std::pair<std::string, std::string>>& values);
    // True while adjust runs the command again (the window keeps its panel as it is).
    bool rerunning() const { return m_rerunning; }

    // CommandRunner::RunTap
    void runStarted(const std::string& name, const std::string& args, const std::vector<std::pair<std::string, std::string>>& held,
                    const ON_Plane& cplane) override;
    void runInput(const Input& in, const Prompt& before) override;
    void runEnded(const std::string& name, bool done) override;
    void runValues(const std::vector<OptionState>& values) override;  // card 71F

private:
    Result throughHistory(const RunRecord& rec, const std::vector<AdjustSlot>& list, const std::map<int, std::string>& newValues);
    void restoreSelection(const std::vector<std::pair<ObjectId, long>>& sel);
    Document& m_doc;
    CommandRunner& m_runner;
    bool m_running = false;  // a run is being recorded
    RunRecord m_open;        // the run under way
    bool m_has = false;      // m_last holds a finished run
    RunRecord m_last;
    bool m_rerunning = false;
};

}  // namespace dn
