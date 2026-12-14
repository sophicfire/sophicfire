// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52C: StructureLayout in the document. A layout run is drawn on the layers "Structure layout::<system>::Primary",
// "::Secondary", "::Supports" (and "::Marks", "::Form" for a copy of the form beside it), each member a curve with its
// role, section and size in its user text, the members of each layer also as one solid mesh, and a summary dot carrying
// the run's numbers (struct.layout.total_length_m, nodes, panels, panels_not_flat ...: what 51B's schedule reads).
//
// Every object of a run carries the run's record: its id, the forms' lasting ids, a fingerprint of their geometry and
// the options it was made with. refreshLayouts() finds the runs whose form changed and draws them again with the same
// options (the window calls it after a second of no changes: the batch-51 rule for live views).
//
// Several systems side by side: layoutCandidates() draws each of 52A's candidates (or all) on its own layer, the
// first on the form, the others beside it with a light copy of the form, and gives the comparison table.
// Card 51C: with design options (core/DesignOptions.h) each candidate is drawn on the form itself as an option of the
// option group "Structure" (kOptionGroup), the first one primary: switching options shows one system at a time, the
// Design Options panel compares them (member length, nodes, panels ...), AcceptOption keeps one. A redrawn run stays
// in its option. LayoutArgs::sideBySide (the old way: each beside the form on its own layer) is kept as the fallback.

#include <functional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/StructureLayout.h"
#include "core/StructureQuick.h"

namespace dn::structure {

// The options of one run (what is kept on its objects to draw it again).
struct LayoutArgs {
    std::string system;
    std::string grid = "auto";
    double spacing = 0;  // model units (0: the system's)
    std::string material;
    std::optional<double> ground;
    std::vector<ON_3dPoint> supports;
    int storeys = 0;
    std::string direction = "auto";
    bool shell = true;
    bool solids = true;
    ON_3dVector offset = ON_3dVector::ZeroVector;  // drawn beside the form (side by side)
    bool formCopy = false;                         // with a light copy of the form there
    bool live = true;                              // drawn again when the form changes
    std::string toText() const;
    static LayoutArgs parse(const std::string& text);
};

constexpr const char* kLayoutRoot = "Structure layout";

struct LayoutRun {
    LayoutResult result;
    std::vector<ObjectId> objects;
    std::string runId, layer;  // the run's layer ("Structure layout::Steel grid shell")
};

// Lays the system out on the forms (objects of `doc`) and draws it, replacing an earlier run of the same system on the
// same forms at the same place. Inside the caller's undo step. floors: 51A's levels are read from the document.
LayoutRun layoutAndBake(Document& doc, const std::vector<ObjectId>& forms, const LayoutArgs& args, const Result* read = nullptr,
                        double deviation = -1);

// 52A's candidates (count of them, 0: all) side by side, each on its own layer; their comparison. The 52B deviation is
// worked out once when `deviation` is true.
struct CandidatesRun {
    std::vector<LayoutRun> runs;
    std::vector<CompareRow> rows;
    Result read;
    double deviation = -1;
    std::string error;
    bool needSupports = false;
};
// Card 51C: asOptions (default) puts each candidate into an option of kOptionGroup, drawn on the form; false: beside
// it on its own layer.
CandidatesRun layoutCandidates(Document& doc, const std::vector<ObjectId>& forms, const LayoutArgs& base, int count, bool deviation,
                               bool asOptions = true);

// The runs whose forms changed since they were drawn (by run id).
std::vector<std::string> staleLayouts(const Document& doc);
// Draws those runs again (inside the caller's undo step); a run whose forms are gone is left as it is. Returns how
// many were redrawn; `said` gets a line for each.
int refreshLayouts(Document& doc, std::string* said = nullptr);

// A form's fingerprint (its geometry's data CRC and box): changed when the form changed.
std::string formFingerprint(const Document& doc, const std::vector<ObjectId>& forms);

// The summary of every run in the document (for 51B's schedule, MCP): system, layer, total length (m), nodes, panels,
// panels not flat, members.
struct LayoutTotals {
    std::string runId, system, name, layer;
    double lengthM = 0;
    int nodes = 0, panels = 0, nonPlanar = 0, members = 0;
    double leaveMm = 0;     // card 52D: roughly how deep the structure is (0: not said)
    int outOfRange = -1;    // card 52D: checks out of their common range (-1: not worked out, a run from before 52D)
    std::string quickLine, quickLineZh;
};
std::vector<LayoutTotals> layoutTotals(const Document& doc);
// Card 51C: only the runs whose summary `counts` takes (the primary design options; one option's scheme).
std::vector<LayoutTotals> layoutTotals(const Document& doc, const std::function<bool(const Object&)>& counts);
// Card 51C: the design option group the candidates go into.
constexpr const char* kOptionGroup = "Structure";

// Card 52D: the quick numbers of every run in the document, as their summary dots keep them (user text struct.quick),
// in the order they were drawn; only `system`'s (an id or a name, any case) when given.
std::vector<Quick> layoutQuicks(const Document& doc, const std::string& system = {});

}  // namespace dn::structure
