// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 60B (docs/commands/batch60_ai_reliability.md, "60B 内核分层题"): the kernel ladder. Tasks in levels, from
// primitives (01) to a combined part (10); each later level builds on the shapes of the earlier ones (shapes.h). Every
// task has its answer worked out: volume, area, centroid, box, closed or not, face / edge / piece counts, in closed form
// where there is one; where there is none the result is measured again by OCCT (on the same brep, converted) and the
// two must agree, and Booleans can also be compared with OCCT's own Boolean of the same inputs.
//
// A task never forces a pass: what fails today is listed in KNOWN_FAILING (known_failing.cpp) with the reason, for the
// kernel cards that come later. The runner (main.cpp) prints one JSON line per task; tools/kernel_ladder/run_ladder.py
// compares them with golden.json and writes docs/内核分层题.md.

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace ladder {

inline constexpr double kTol = 0.001;  // the model tolerance every task builds with (millimetres)

// How long `f` takes, in milliseconds (for Made::opMs).
template <class F>
double timed(F&& f)
{
    const auto t0 = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// What a task made: closed solids or open surfaces, or nothing (with why).
struct Made {
    std::vector<std::unique_ptr<ON_Brep>> breps;
    std::string why;      // set when nothing was made, or worth saying
    // A second answer worked out another way (OCCT's own Boolean of the same inputs, twice a half ...): the volume must
    // agree with it (< 0: none).
    double refVolume = -1;
    std::string refName = "OCCT's Boolean";
    std::string refWhy;  // why there is none, when one was asked for
    // Card HARD (docs/commands/hard_cases.md): what a task found wrong with its own result, measured where the usual
    // totals cannot say it (a blend's seam is not tangent, a cut gave the wrong regions): each one is a failure.
    std::vector<std::string> problems;
    // A result that is a curve (BlendCrv): made, though there is no brep to measure.
    std::vector<std::unique_ptr<ON_Curve>> curves;
    // The time of the operation under test alone, in milliseconds, when the task measured it (the hard cases do: making
    // the inputs and OCCT's reference are then left out of the task's time); -1: the whole of make() is timed.
    double opMs = -1;
    void add(std::unique_ptr<ON_Brep> b)
    {
        if (b) breps.push_back(std::move(b));
    }
};

struct Box {
    ON_3dPoint lo = ON_3dPoint::Origin, hi = ON_3dPoint::Origin;
};

// The answer. Unset fields are not checked (they are still measured and kept in golden.json).
struct Expect {
    std::optional<double> volume, area;  // all pieces together
    std::optional<ON_3dPoint> centroid;  // of the volume (closed) or of the area (open)
    std::optional<Box> box;
    std::optional<bool> closed;          // every piece a valid closed solid
    std::optional<int> faces, edges, pieces;
    bool refused = false;                // the right answer is no result (and a reason)
    bool crossCheck = false;             // measure every piece again with OCCT; volume, area and centroid must agree
    double rel = 1e-4;                   // relative tolerance of volume and area
    double centroidTol = -1;             // absolute (< 0: rel times the box's diagonal)
    double boxTol = -1;                  // absolute (< 0: rel times the box's diagonal, at least 10 tol)
};

struct Task {
    std::string id;      // "02_union_overlap": the level is its first two digits
    std::string what;    // a line of plain words
    bool fast = true;    // in the fast subset (ctest's default and dnurbs_occt_tests)
    bool needsOcct = false;  // made with OCCT's algorithms (variable fillets, thicken ...) or cross-checked by it
    std::function<Made()> make;
    Expect expect;
    std::string level() const { return id.substr(0, 2); }
};

// What was measured, and the verdict.
struct Measured {
    double volume = 0, area = 0;
    ON_3dPoint centroid = ON_3dPoint::Origin;
    Box box;
    bool closed = false;
    int faces = 0, edges = 0, pieces = 0;
    double occtVolume = -1, occtArea = -1;
    ON_3dPoint occtCentroid = ON_3dPoint::UnsetPoint;
};

struct Outcome {
    std::string id, status;  // pass, fail, known (fails and is in KNOWN_FAILING), fixed (in KNOWN_FAILING but passes), skip
    double ms = 0;
    Measured m;
    std::vector<std::string> failures;
    std::string why, known;
};

std::vector<Task>& tasks();
struct Add {
    Add(Task t);
};

// KNOWN_FAILING: task id -> why it fails today (known_failing.cpp).
const std::vector<std::pair<std::string, std::string>>& knownFailing();
std::string knownReason(const std::string& id);

// Whether OCCT is linked into this program (the cross-checks need it).
bool haveOcct();
// The hooks the app installs as it starts (OCCT's rounding, face offsetting, Boolean fallback, face ops).
void installAppHooks();

Outcome run(const Task& t);
std::string toJson(const Outcome& o, const Task& t);

// ---- helpers for writing tasks
Made one(std::unique_ptr<ON_Brep> b, const std::string& why = {});
// Measured totals of a set of breps (no verdict).
Measured measure(const std::vector<const ON_Brep*>& bs);
// OCCT's own Boolean of a and b (0 union, 1 a minus b, 2 intersection): its volume, or -1 with why.
double occtBooleanVolume(const ON_Brep& a, const ON_Brep& b, int op, std::string& why);

}  // namespace ladder

#define LADDER_CAT2(a, b) a##b
#define LADDER_CAT(a, b) LADDER_CAT2(a, b)
#define LADDER_TASK static ladder::Add LADDER_CAT(ladder_task_, __LINE__) = ladder::Task
