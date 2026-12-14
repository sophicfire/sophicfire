// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointSteppingCommands.h"

#include <set>

#include "core/ControlPoints.h"

namespace dn {

namespace {
std::string count(size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
}  // namespace

Step StepPointsCommand::start(CommandContext& ctx, const std::string&)
{
    const auto chosen = ctx.doc.selectedPoints();
    if (chosen.empty()) return {Step::State::Done, {}, "Select a control point first."};
    bool curveV = false, mesh = false, atEnd = false;
    std::vector<std::pair<ObjectId, int>> next;
    for (const auto& [id, idx] : chosen) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry& g = *o->geometry;
        const int total = int(controlPoints(g).size());
        for (int k : idx) {
            bool end = false;
            int to = nextControlPoint(g, k, m_dir, m_step, end);
            // Hidden points are passed over (as far as the end, or once round).
            for (int guard = 0; to >= 0 && !end && to != k && ctx.doc.isPointHidden(id, to) && guard < total; ++guard)
                to = nextControlPoint(g, to, m_dir, m_step, end);
            if (to < 0) {
                if (ON_Curve::Cast(&g)) curveV = true;
                else mesh = true;
                if (!m_add) next.push_back({id, k});  // stays as it is
                continue;
            }
            if (end || ctx.doc.isPointHidden(id, to)) {
                atEnd = true;
                to = k;
            }
            next.push_back({id, to});
        }
    }
    if (!m_add) ctx.doc.clearPointSelection();
    for (const auto& [id, k] : next) ctx.doc.selectPoint(id, k);
    std::string msg;
    auto add = [&](const std::string& t) { msg += (msg.empty() ? "" : " ") + t; };
    if (curveV) add("A curve has only one direction (U): use NextU or PrevU.");
    if (mesh) add("Mesh vertices and solid corners have no U or V order to step along.");
    if (atEnd) add("Some points are at the end of their row and stay there.");
    return {Step::State::Done, {}, msg};
}

Step PointVisibilityCommand::start(CommandContext& ctx, const std::string&)
{
    Document& doc = ctx.doc;
    if (m_kind == Kind::Hide) {
        const auto chosen = doc.selectedPoints();
        if (chosen.empty()) return {Step::State::Done, {}, "Select control points to hide first."};
        size_t n = 0;
        for (const auto& [id, idx] : chosen)
            for (int k : idx) doc.hidePoint(id, k), ++n;
        return {Step::State::Done, {}, count(n, "control point") + " hidden."};
    }
    if (m_kind == Kind::Show) {
        // Points that come back are selected, ready to work on; the rest of the point selection is let go.
        std::vector<std::pair<ObjectId, std::vector<int>>> shown;
        size_t n = 0;
        for (ObjectId id : doc.objectsWithPointsOn())
            if (doc.hasHiddenPoints(id)) {
                shown.push_back({id, doc.showPoints(id)});
                n += shown.back().second.size();
            }
        if (!n) return {Step::State::Done, {}, "No hidden control points."};
        doc.clearPointSelection();
        for (const auto& [id, idx] : shown)
            for (int k : idx) doc.selectPoint(id, k);
        return {Step::State::Done, {}, count(n, "control point") + " shown."};
    }
    // Invert: on every object with points on, the selected ones let go and the others (not hidden) selected.
    const auto objects = doc.objectsWithPointsOn();
    if (objects.empty()) return {Step::State::Done, {}, "No control points are on: use PointsOn first."};
    std::vector<std::pair<ObjectId, int>> pick;
    for (ObjectId id : objects) {
        const int total = int(controlPoints(*doc.find(id)->geometry).size());
        for (int k = 0; k < total; ++k)
            if (!doc.isPointSelected(id, k) && !doc.isPointHidden(id, k)) pick.push_back({id, k});
    }
    doc.clearPointSelection();
    for (const auto& [id, k] : pick) doc.selectPoint(id, k);
    return {Step::State::Done, {}, count(pick.size(), "control point") + " selected."};
}

}  // namespace dn

using dn::StepPointsCommand;
DN_COMMAND("NextU", StepPointsCommand(0, 1, false, "NextU"))
DN_COMMAND("PrevU", StepPointsCommand(0, -1, false, "PrevU"))
DN_COMMAND("NextV", StepPointsCommand(1, 1, false, "NextV"))
DN_COMMAND("PrevV", StepPointsCommand(1, -1, false, "PrevV"))
DN_COMMAND("AddNextU", StepPointsCommand(0, 1, true, "AddNextU"))
DN_COMMAND("AddPrevU", StepPointsCommand(0, -1, true, "AddPrevU"))
DN_COMMAND("AddNextV", StepPointsCommand(1, 1, true, "AddNextV"))
DN_COMMAND("AddPrevV", StepPointsCommand(1, -1, true, "AddPrevV"))
DN_COMMAND("HidePt", dn::PointVisibilityCommand(dn::PointVisibilityCommand::Kind::Hide))
DN_COMMAND("ShowPt", dn::PointVisibilityCommand(dn::PointVisibilityCommand::Kind::Show))
DN_COMMAND("InvertPt", dn::PointVisibilityCommand(dn::PointVisibilityCommand::Kind::Invert))
