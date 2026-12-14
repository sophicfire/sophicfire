// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AxisNudgeCommands.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/BoundingBox.h"
#include "core/ControlPoints.h"
#include "core/commands/TransformCommand.h"

namespace dn {

NudgeSteps& nudgeSteps()
{
    static NudgeSteps s;
    return s;
}

std::function<void(const NudgeSteps&)>& onNudgeStepsChanged()
{
    static std::function<void(const NudgeSteps&)> f;
    return f;
}

namespace {

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// The box of what is nudged, in `frame`'s coordinates: whole objects, and the selected control points of the others.
ON_BoundingBox targetBox(const Document& doc, const std::vector<ObjectId>& targets, const ON_Plane& frame)
{
    std::vector<const ON_Geometry*> whole;
    ON_BoundingBox box;
    const auto chosen = doc.selectedPoints();
    for (ObjectId id : targets) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (!movesPointsOnly(doc, id)) {
            whole.push_back(o->geometry.get());
            continue;
        }
        const auto pts = controlPoints(*o->geometry);
        for (int i : chosen.at(id))
            if (i >= 0 && i < int(pts.size())) {
                const ON_3dVector v = pts[size_t(i)] - frame.origin;
                box.Set(ON_3dPoint(v * frame.xaxis, v * frame.yaxis, v * frame.zaxis), box.IsValid());
            }
    }
    if (!whole.empty()) box.Union(tightBoxIn(whole, frame));
    return box;
}

}  // namespace

Step AxisNudgeCommand::start(CommandContext& ctx, const std::string&)
{
    const auto targets = transformTargets(ctx.doc);
    if (targets.empty()) return {Step::State::Done, {}, "Select objects or control points first."};
    const ON_Plane frame = m_world ? ON_Plane(ON_xy_plane) : ctx.cplane;
    const ON_3dVector axis = m_axis == 0 ? frame.xaxis : m_axis == 1 ? frame.yaxis : frame.zaxis;
    const NudgeSteps steps = nudgeSteps();
    const char* axisName = m_axis == 0 ? "X" : m_axis == 1 ? "Y" : "Z";
    const std::string along = std::string(" along ") + (m_world ? "World " : "CPlane ") + axisName;

    // What is nudged, for the history line.
    size_t objects = 0, points = 0;
    const auto chosen = ctx.doc.selectedPoints();
    for (ObjectId id : targets) {
        if (movesPointsOnly(ctx.doc, id)) points += chosen.at(id).size();
        else ++objects;
    }
    std::string what;
    if (objects) what = std::to_string(objects) + (objects == 1 ? " object" : " objects");
    if (points) what += (what.empty() ? "" : " and ") + std::to_string(points) + (points == 1 ? " control point" : " control points");

    ON_Xform xf;
    std::string msg;
    if (m_kind == Kind::Move) {
        const double d = m_negative ? -steps.distance : steps.distance;
        xf = ON_Xform::TranslationTransformation(axis * d);
        msg = "Moved " + what + " " + lengthText(ctx.doc, std::abs(d)) + along + (m_negative ? "-" : "+") + ".";
    } else {
        // About the middle of what is nudged, measured along the axes used.
        const ON_BoundingBox box = targetBox(ctx.doc, targets, frame);
        if (!box.IsValid()) return {Step::State::Done, {}, "Nothing to scale."};
        const ON_3dPoint c = box.Center();
        ON_Plane at = frame;
        at.origin = frame.PointAt(c.x, c.y, c.z);
        at.UpdateEquation();
        const double grow = 1 + steps.percent / 100.0;
        const double f = m_kind == Kind::Expand ? grow : 1 / grow;
        xf = ON_Xform::ScaleTransformation(at, m_axis == 0 ? f : 1, m_axis == 1 ? f : 1, m_axis == 2 ? f : 1);
        msg = std::string(m_kind == Kind::Expand ? "Expanded " : "Compressed ") + what + " ×" + number(f) + along + ".";
    }
    std::vector<ObjectId> copies;
    const std::string problem = applyTransform(ctx.doc, targets, xf, false, copies);
    if (!problem.empty()) msg += " " + problem;
    return {Step::State::Done, {}, msg};
}

// ---------------------------------------------------------------- StepSize

Prompt StepSizeCommand::prompt() const
{
    Prompt p;
    if (m_stage == 0) {
        p.text = "Distance step <" + number(m_steps.distance) + ">";
    } else {
        p.text = "Scale step in percent <" + number(m_steps.percent) + "%>";
    }
    p.options = {{"Distance", number(m_steps.distance)}, {"Scale", number(m_steps.percent) + "%"}};
    return p;
}

Step StepSizeCommand::start(CommandContext&, const std::string& args)
{
    m_steps = nudgeSteps();
    m_stage = 0;
    // From a macro: "StepSize 0.5 50%" sets both at once.
    if (!args.empty()) {
        char* end = nullptr;
        const double d = std::strtod(args.c_str(), &end);
        if (end != args.c_str() && d > 0) {
            m_steps.distance = d;
            const double p = std::strtod(end, nullptr);
            if (p > 0) m_steps.percent = p;
            return finish();
        }
    }
    return {Step::State::Continue, prompt(), {}};
}

Step StepSizeCommand::finish()
{
    nudgeSteps() = m_steps;
    if (onNudgeStepsChanged()) onNudgeStepsChanged()(m_steps);
    return {Step::State::Done, {}, "Distance step " + number(m_steps.distance) + ", scale step " + number(m_steps.percent) + "%."};
}

Step StepSizeCommand::input(CommandContext&, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (m_stage == 0) {
            m_stage = 1;
            return {Step::State::Continue, prompt(), {}};
        }
        return finish();
    }
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text;
        std::string low;
        for (char ch : t) low += char(std::tolower(static_cast<unsigned char>(ch)));
        if (std::string("distance").rfind(low, 0) == 0 || std::string("scale").rfind(low, 0) == 0) {
            m_stage = low[0] == 'd' ? 0 : 1;  // an option chosen: ask for that step
            return {Step::State::Continue, prompt(), {}};
        }
        const bool percent = !t.empty() && t.back() == '%';
        if (percent) t.pop_back();
        char* end = nullptr;
        const double v = std::strtod(t.c_str(), &end);
        if (end == t.c_str() || *end != '\0' || !(v > 0) || !std::isfinite(v))
            return {Step::State::Continue, prompt(), "Type a number above zero."};
        if (m_stage == 0 && !percent) {
            m_steps.distance = v;
            m_stage = 1;
            return {Step::State::Continue, prompt(), {}};
        }
        m_steps.percent = v;
        return finish();
    }
    return {Step::State::Continue, prompt(), {}};
}

}  // namespace dn

using dn::AxisNudgeCommand;
using K = AxisNudgeCommand::Kind;
DN_COMMAND("MoveX", AxisNudgeCommand(K::Move, 0, false, false, "MoveX"))
DN_COMMAND("MoveX-", AxisNudgeCommand(K::Move, 0, true, false, "MoveX-"))
DN_COMMAND("MoveY", AxisNudgeCommand(K::Move, 1, false, false, "MoveY"))
DN_COMMAND("MoveY-", AxisNudgeCommand(K::Move, 1, true, false, "MoveY-"))
DN_COMMAND("MoveZ", AxisNudgeCommand(K::Move, 2, false, false, "MoveZ"))
DN_COMMAND("MoveZ-", AxisNudgeCommand(K::Move, 2, true, false, "MoveZ-"))
DN_COMMAND("MoveWorldX", AxisNudgeCommand(K::Move, 0, false, true, "MoveWorldX"))
DN_COMMAND("MoveWorldX-", AxisNudgeCommand(K::Move, 0, true, true, "MoveWorldX-"))
DN_COMMAND("MoveWorldY", AxisNudgeCommand(K::Move, 1, false, true, "MoveWorldY"))
DN_COMMAND("MoveWorldY-", AxisNudgeCommand(K::Move, 1, true, true, "MoveWorldY-"))
DN_COMMAND("MoveWorldZ", AxisNudgeCommand(K::Move, 2, false, true, "MoveWorldZ"))
DN_COMMAND("MoveWorldZ-", AxisNudgeCommand(K::Move, 2, true, true, "MoveWorldZ-"))
DN_COMMAND("CompressalongX", AxisNudgeCommand(K::Compress, 0, false, false, "CompressalongX"))
DN_COMMAND("CompressalongY", AxisNudgeCommand(K::Compress, 1, false, false, "CompressalongY"))
DN_COMMAND("CompressalongZ", AxisNudgeCommand(K::Compress, 2, false, false, "CompressalongZ"))
DN_COMMAND("CompressalongWorldX", AxisNudgeCommand(K::Compress, 0, false, true, "CompressalongWorldX"))
DN_COMMAND("CompressalongWorldY", AxisNudgeCommand(K::Compress, 1, false, true, "CompressalongWorldY"))
DN_COMMAND("CompressalongWorldZ", AxisNudgeCommand(K::Compress, 2, false, true, "CompressalongWorldZ"))
DN_COMMAND("ExpandalongX", AxisNudgeCommand(K::Expand, 0, false, false, "ExpandalongX"))
DN_COMMAND("ExpandalongY", AxisNudgeCommand(K::Expand, 1, false, false, "ExpandalongY"))
DN_COMMAND("ExpandalongZ", AxisNudgeCommand(K::Expand, 2, false, false, "ExpandalongZ"))
DN_COMMAND("ExpandalongWorldX", AxisNudgeCommand(K::Expand, 0, false, true, "ExpandalongWorldX"))
DN_COMMAND("ExpandalongWorldY", AxisNudgeCommand(K::Expand, 1, false, true, "ExpandalongWorldY"))
DN_COMMAND("ExpandalongWorldZ", AxisNudgeCommand(K::Expand, 2, false, true, "ExpandalongWorldZ"))
DN_COMMAND("StepSize", dn::StepSizeCommand())
