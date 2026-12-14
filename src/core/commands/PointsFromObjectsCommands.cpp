// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointsFromObjectsCommands.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <vector>

#include "core/ClosestBetween.h"
#include "core/PointInput.h"
#include "core/PointsFromObjects.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

Prompt selectPrompt(const char* text)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    return p;
}

std::string pointsMade(std::size_t n) { return std::to_string(n) + (n == 1 ? " point added." : " points added."); }

// Adds the points on the current layer and selects them (only them).
std::vector<ObjectId> addPoints(Document& doc, const std::vector<ON_3dPoint>& pts)
{
    std::vector<ObjectId> ids;
    for (const ON_3dPoint& p : pts)
        if (const ObjectId id = doc.add(ON_Point(p))) ids.push_back(id);
    doc.clearPointSelection();
    doc.setSelection(ids);
    return ids;
}

std::vector<ObjectId> selectedCurves(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (ON_Curve::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

}  // namespace

// ---- ExtractPt

Step ExtractPtCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.doc.hasSelectedPoints() || !ctx.doc.selected().empty()) return run(ctx);
    return cont(selectPrompt("Select objects to extract points from. Press Enter when done"));
}

Step ExtractPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter)
        return cont(selectPrompt("Select objects to extract points from. Press Enter when done"),
                    "Select objects in a viewport, then press Enter.");
    return run(ctx);
}

Step ExtractPtCommand::run(CommandContext& ctx)
{
    std::vector<ON_3dPoint> pts;
    const std::map<ObjectId, std::vector<int>> chosen = ctx.doc.selectedPoints();
    if (!chosen.empty()) {
        // Only the control points picked (docs/commands/points_from_objects.md, item 2).
        for (const auto& [id, indices] : chosen) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            const std::vector<ON_3dPoint> all = extractablePoints(*o->geometry);
            for (int i : indices)
                if (i >= 0 && i < int(all.size())) pts.push_back(all[i]);
        }
    } else {
        int without = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            const std::vector<ON_3dPoint> all = extractablePoints(*o->geometry);
            if (all.empty()) ++without;
            pts.insert(pts.end(), all.begin(), all.end());
        }
        if (pts.empty())
            return {Step::State::Cancelled, {}, without ? "The selected objects have no control points to extract." : "Nothing selected."};
    }
    if (pts.empty()) return {Step::State::Cancelled, {}, "No control points selected."};
    const auto ids = addPoints(ctx.doc, pts);
    return {Step::State::Done, {}, pointsMade(ids.size())};
}

// ---- CrvStart / CrvEnd

Step CrvEndPtCommand::start(CommandContext& ctx, const std::string&)
{
    if (!selectedCurves(ctx.doc).empty()) return run(ctx);
    return cont(selectPrompt("Select curves. Press Enter when done"));
}

Step CrvEndPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter)
        return cont(selectPrompt("Select curves. Press Enter when done"), "Select curves in a viewport, then press Enter.");
    return run(ctx);
}

Step CrvEndPtCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> curves = selectedCurves(ctx.doc);
    if (curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
    std::vector<ON_3dPoint> pts;
    for (ObjectId id : curves)
        pts.push_back(curveEndPoint(*ON_Curve::Cast(ctx.doc.find(id)->geometry.get()), m_end));
    const auto ids = addPoints(ctx.doc, pts);
    return {Step::State::Done, {}, pointsMade(ids.size())};
}

// ---- ClosestPt

bool& ClosestPtCommand::rememberedCreatePoint()
{
    static bool on = true;
    return on;
}

bool& ClosestPtCommand::rememberedCreateLine()
{
    static bool on = false;
    return on;
}

ClosestPtCommand::ClosestPtCommand() : m_createPoint(rememberedCreatePoint()), m_createLine(rememberedCreateLine()) {}

Prompt ClosestPtCommand::basePrompt() const
{
    Prompt p;
    p.text = "Base point";
    p.options = {{"CreatePoint", m_createPoint ? "Yes" : "No"}, {"CreateLine", m_createLine ? "Yes" : "No"}, {"Object", ""}};
    return p;
}

Prompt ClosestPtCommand::referencePrompt() const
{
    Prompt p = selectPrompt("Select the object to measure to. Press Enter when done");
    p.options = {{"CreatePoint", m_createPoint ? "Yes" : "No"}, {"CreateLine", m_createLine ? "Yes" : "No"}};
    return p;
}

Step ClosestPtCommand::askReference(CommandContext& ctx)
{
    m_objectMode = true;
    m_asking = true;
    ctx.doc.clearPointSelection();
    ctx.doc.clearSelection();
    return cont(referencePrompt());
}

Step ClosestPtCommand::start(CommandContext& ctx, const std::string& args)
{
    m_objectMode = lower(args) == "object";
    m_objects = ctx.doc.selected();
    if (m_objects.empty()) return cont(selectPrompt("Select objects for closest point. Press Enter when done"));
    if (m_objectMode) return askReference(ctx);
    m_asking = true;
    return cont(basePrompt());
}

Step ClosestPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_asking) {
        if (in.kind != Input::Kind::Enter)
            return cont(selectPrompt("Select objects for closest point. Press Enter when done"),
                        "Select objects in a viewport, then press Enter.");
        m_objects = ctx.doc.selected();
        if (m_objects.empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
        if (m_objectMode) return askReference(ctx);
        m_asking = true;
        return cont(basePrompt());
    }
    if (m_objectMode) {
        if (in.kind == Input::Kind::Text && startsOption(in.text, "CreatePoint")) {
            m_createPoint = !m_createPoint;
            return cont(referencePrompt());
        }
        if (in.kind == Input::Kind::Text && startsOption(in.text, "CreateLine")) {
            m_createLine = !m_createLine;
            return cont(referencePrompt());
        }
        if (in.kind != Input::Kind::Enter)
            return cont(referencePrompt(), "Select the other object in a viewport, then press Enter.");
        std::vector<ObjectId> picked;
        for (ObjectId id : ctx.doc.selected())
            if (std::find(m_objects.begin(), m_objects.end(), id) == m_objects.end()) picked.push_back(id);
        if (picked.size() != 1)
            return cont(referencePrompt(), picked.empty() ? "Select the object to measure to (one that was not picked "
                                                            "before), then press Enter."
                                                          : "Select only one object to measure to.");
        return runObject(ctx, picked.front());
    }
    if (in.kind == Input::Kind::Point) return run(ctx, in.point);
    if (in.kind == Input::Kind::Enter) return cont(basePrompt(), "Pick the base point.");
    if (in.kind != Input::Kind::Text) return cont(basePrompt());
    if (startsOption(in.text, "CreatePoint")) {
        m_createPoint = !m_createPoint;
        return cont(basePrompt());
    }
    if (startsOption(in.text, "CreateLine")) {
        m_createLine = !m_createLine;
        return cont(basePrompt());
    }
    if (startsOption(in.text, "Object")) return askReference(ctx);
    if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
        ctx.lastPoint = p;
        return run(ctx, *p);
    }
    return cont(basePrompt(), "Unknown input: \"" + in.text + "\"");
}

Step ClosestPtCommand::run(CommandContext& ctx, const ON_3dPoint& base)
{
    if (!m_createPoint && !m_createLine)
        return cont(basePrompt(), "Nothing to make: set CreatePoint or CreateLine to Yes.");
    std::vector<ObjectId> made;
    int skipped = 0;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        ON_3dPoint q;
        if (!o || !o->geometry || !closestPointOn(*o->geometry, base, q)) {
            ++skipped;
            continue;
        }
        if (m_createPoint)
            if (const ObjectId pid = ctx.doc.add(ON_Point(q))) made.push_back(pid);
        if (m_createLine && base.DistanceTo(q) > ON_ZERO_TOLERANCE)
            if (const ObjectId lid = ctx.doc.add(ON_LineCurve(base, q))) made.push_back(lid);
    }
    rememberedCreatePoint() = m_createPoint;
    rememberedCreateLine() = m_createLine;
    ctx.doc.clearPointSelection();
    ctx.doc.setSelection(made);
    if (made.empty()) return {Step::State::Cancelled, {}, "No closest point found on the selected objects."};
    std::string msg = std::to_string(m_objects.size() - skipped) + (m_objects.size() - skipped == 1 ? " closest point" : " closest points");
    msg += " found.";
    if (skipped) msg += " " + std::to_string(skipped) + " object(s) of a kind it does not measure were skipped.";
    return {Step::State::Done, {}, msg};
}

Step ClosestPtCommand::runObject(CommandContext& ctx, ObjectId reference)
{
    if (!m_createPoint && !m_createLine)
        return cont(referencePrompt(), "Nothing to make: set CreatePoint or CreateLine to Yes.");
    const Object* ref = ctx.doc.find(reference);
    if (!ref || !ref->geometry) return cont(referencePrompt(), "Select the object to measure to.");
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<ObjectId> made;
    std::vector<std::string> lines;
    int skipped = 0;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        ClosestPair pair;
        if (!o || !o->geometry || !closestBetween(*o->geometry, *ref->geometry, tol, pair)) {
            ++skipped;
            continue;
        }
        if (m_createPoint) {
            if (const ObjectId pid = ctx.doc.add(ON_Point(pair.a))) made.push_back(pid);
            if (!pair.touching)
                if (const ObjectId pid = ctx.doc.add(ON_Point(pair.b))) made.push_back(pid);
        }
        if (m_createLine && pair.distance > ON_ZERO_TOLERANCE)
            if (const ObjectId lid = ctx.doc.add(ON_LineCurve(pair.a, pair.b))) made.push_back(lid);
        std::string line = "Closest distance " + lengthText(ctx.doc, pair.distance, 3) + " (between #" +
                           std::to_string(id) + " and #" + std::to_string(reference) + ")";
        if (pair.touching) line += ": they touch / intersect";
        else if (pair.stretch) line += "; the distance is the same along a stretch, one place shown";
        lines.push_back(line + ".");
    }
    rememberedCreatePoint() = m_createPoint;
    rememberedCreateLine() = m_createLine;
    ctx.doc.clearPointSelection();
    ctx.doc.setSelection(made);
    if (lines.empty()) return {Step::State::Cancelled, {}, "These objects are of a kind it does not measure."};
    std::string msg;
    for (const std::string& l : lines) msg += (msg.empty() ? "" : " ") + l;
    if (skipped) msg += " " + std::to_string(skipped) + " object(s) of a kind it does not measure were skipped.";
    return {Step::State::Done, {}, msg};
}

Preview ClosestPtCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_asking || !cursor.IsValid()) return pv;
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        ON_3dPoint q;
        if (!o || !o->geometry || !closestPointOn(*o->geometry, cursor, q)) continue;
        pv.guides.push_back({cursor, q});
        pv.markers.push_back(q);
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("ExtractPt", dn::ExtractPtCommand())
DN_COMMAND("CrvStart", dn::CrvEndPtCommand(false))
DN_COMMAND("CrvEnd", dn::CrvEndPtCommand(true))
DN_COMMAND("ClosestPt", dn::ClosestPtCommand())
