// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card GENSLIDER (docs/commands/code_generators.md §10): a code generator's parameter driven by a slider.
//
// A drag is one change: however many times the generator runs while the slider moves, what is left is one undo step and
// one "RunGenerator Id=ID name=VALUE" line on the "All actions" page, the value it was let go at.
//   - live (the run's last time under kLiveBelowSeconds, or not known yet): each value the slider reaches is run as it
//     comes (pump), at most one at a time, the newest value winning; before each run the one shown before is taken back
//     (its undo step dropped, its action lines taken back), so the model only ever holds one preview. A run that turns
//     out slow switches the drag to the other way.
//   - on release (slower runs): the value shows while dragging and runs once when the slider is let go.
// A script this Sophicfire does not trust is never run by a drag (begin says why; RunGenerator Id= asks the person).
// No Qt: the window (and the tests) give the runner of a line and call pump from their own event loop.

#include <cstdint>
#include <functional>
#include <string>

#include "core/ActionLog.h"
#include "core/Generators.h"

namespace dn {
class Document;
}

namespace dn::gen {

// The line that sets one value of the run `id` belongs to ("RunGenerator Id=ID name=VALUE"), the value read as its type
// from what was typed (or a slider's number) and kept in its range. Empty with `why` when it may not run: not a generator's
// object, no such parameter, a value that does not read, or a script not trusted here (never run from the panel without
// the person's yes: `untrusted` set, and RunGenerator Id= asks).
std::string valueLine(const Document& doc, ObjectId id, const std::string& param, const std::string& typed, std::string* why, bool* untrusted = nullptr);

class Drag {
public:
    // Runs one RunGenerator line as a command does (its own undo step, its line on the actions page); true when it ran.
    using RunLine = std::function<bool(const std::string& line)>;
    explicit Drag(Document& doc, RunLine run = {});
    void setRunner(RunLine run) { m_run = std::move(run); }
    void setActions(ActionRecorder* a) { m_actions = a; }
    // Told after a preview was taken back (the window drops the lines it said from its command history).
    void setTakenBack(std::function<void()> f) { m_takenBack = std::move(f); }
    void setLiveBelow(double seconds) { m_liveBelow = seconds; }

    // Starts dragging parameter `param` (a number or an integer) of the run object `id` belongs to. False with `why`: not a
    // generator's object, not a number, not trusted here, a command still running.
    bool begin(ObjectId id, const std::string& param, std::string* why);
    bool active() const { return m_active; }
    // Runs while dragging (else when let go).
    bool live() const { return m_live; }
    // The slider moved: the value kept in range and on its steps (returned).
    double move(double v);
    double value() const { return m_wanted; }
    double startValue() const { return m_start; }
    // A value reached that has not run yet (live only).
    bool pending() const;
    // Live: the newest value run (the one shown before taken back first). False when nothing ran (not live, nothing new,
    // or a run under way).
    bool pump();
    struct Result {
        bool ran = false;  // the model changed (one undo step, one line)
        bool ok = true;    // false: the last run failed (said by the runner)
        double value = 0;
        int previews = 0;  // runs while dragging
    };
    // Let go: the value then is the one kept (run now unless the last preview was that value already).
    Result end();
    // Escape: the model back as it was before the drag.
    void cancel();
    int previews() const { return m_previews; }
    double lastSeconds() const { return m_seconds; }  // the latest run's time (negative: none yet)
    const std::string& generator() const { return m_generator; }
    const std::string& runId() const { return m_runId; }

private:
    bool runValue(double v);
    void takeBack();
    std::string lineFor(double v) const;

    Document& m_doc;
    RunLine m_run;
    ActionRecorder* m_actions = nullptr;
    std::function<void()> m_takenBack;
    double m_liveBelow = kLiveBelowSeconds;
    bool m_active = false, m_live = false, m_running = false, m_previewKept = false, m_lastFailed = false;
    ObjectId m_id = 0;
    Param m_param;
    std::string m_generator, m_runId;
    double m_start = 0, m_wanted = 0, m_ran = 0;  // m_ran: the value tried last (the start when none)
    size_t m_undoMark = 0;
    ActionRecorder::Mark m_actionsMark;
    int m_previews = 0;
    double m_seconds = -1;
};

}  // namespace dn::gen
