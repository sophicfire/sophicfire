// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ThroughPointsCommands.h"

#include <algorithm>
#include <cctype>

#include "core/PointInput.h"
#include "core/ThroughPoints.h"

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

// Selected point objects (in selection order) and point clouds.
void selectedPoints(const Document& doc, std::vector<ON_3dPoint>& points, std::vector<const ON_PointCloud*>& clouds)
{
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id)) {
            if (const auto* p = ON_Point::Cast(o->geometry.get())) points.push_back(p->point);
            else if (const auto* pc = ON_PointCloud::Cast(o->geometry.get())) clouds.push_back(pc);
        }
}

}  // namespace

// ---- CurveThroughPt, CurveThroughPolyline

CurveThroughPtCommand::Options& CurveThroughPtCommand::remembered(bool polyline)
{
    static Options pt, pl;
    return polyline ? pl : pt;
}

CurveThroughPtCommand::CurveThroughPtCommand(bool polyline) : m_polyline(polyline), m_opt(remembered(polyline)) {}

Prompt CurveThroughPtCommand::prompt() const
{
    Prompt p;
    if (m_askingDegree) {
        p.text = "Degree <" + std::to_string(m_opt.degree) + ">";
        return p;
    }
    p.text = m_polyline ? "Select polylines. Press Enter when done" : "Select points or point clouds. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"Degree", std::to_string(m_opt.degree)},
                 {"Type", m_opt.interpolate ? "Interpolate" : "ControlPoints"},
                 {"Closed", m_opt.closed ? "Yes" : "No"}};
    return p;
}

std::vector<std::vector<ON_3dPoint>> CurveThroughPtCommand::pointSets(const CommandContext& ctx,
                                                                      std::vector<bool>& closedSets) const
{
    std::vector<std::vector<ON_3dPoint>> sets;
    closedSets.clear();
    if (m_polyline) {
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!c || !polylineVertices(*c, v, closed)) continue;
            sets.push_back(std::move(v));
            closedSets.push_back(closed || m_opt.closed);
        }
        return sets;
    }
    std::vector<ON_3dPoint> points;
    std::vector<const ON_PointCloud*> clouds;
    selectedPoints(ctx.doc, points, clouds);
    if (!points.empty()) {
        sets.push_back(chainNearest(points));
        closedSets.push_back(m_opt.closed);
    }
    for (const ON_PointCloud* pc : clouds) {
        sets.emplace_back(pc->m_P.Array(), pc->m_P.Array() + pc->m_P.Count());
        closedSets.push_back(m_opt.closed);
    }
    return sets;
}

Step CurveThroughPtCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a == "control point" || a == "controlpoints") m_opt.interpolate = false;
    else if (a == "interpolated" || a == "interpolate") m_opt.interpolate = true;
    std::vector<bool> closed;
    if (!pointSets(ctx, closed).empty()) return run(ctx);
    return cont(prompt());
}

Step CurveThroughPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askingDegree) {
        if (in.kind == Input::Kind::Enter) {
            m_askingDegree = false;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || *v < 1 || *v > 11 || *v != double(int(*v))) return cont(prompt(), "The degree is a whole number from 1 to 11.");
        m_opt.degree = int(*v);
        m_askingDegree = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    if (in.kind != Input::Kind::Text)
        return cont(prompt(), m_polyline ? "Select polylines in a viewport, then press Enter."
                                         : "Select points in a viewport, then press Enter.");
    if (startsOption(in.text, "Degree")) {
        m_askingDegree = true;
        return cont(prompt());
    }
    if (startsOption(in.text, "Type")) {
        m_opt.interpolate = !m_opt.interpolate;
        return cont(prompt());
    }
    if (startsOption(in.text, "Interpolate")) {
        m_opt.interpolate = true;
        return cont(prompt());
    }
    if (startsOption(in.text, "ControlPoints")) {
        m_opt.interpolate = false;
        return cont(prompt());
    }
    if (startsOption(in.text, "Closed")) {
        m_opt.closed = !m_opt.closed;
        return cont(prompt());
    }
    return cont(prompt(), "Unknown input: \"" + in.text + "\"");
}

Step CurveThroughPtCommand::run(CommandContext& ctx)
{
    std::vector<bool> closed;
    const auto sets = pointSets(ctx, closed);
    if (sets.empty())
        return cont(prompt(), m_polyline ? "No polylines selected." : "No points or point clouds selected.");
    std::vector<ObjectId> made;
    int tooFew = 0;
    for (size_t i = 0; i < sets.size(); ++i) {
        auto c = curveFromPoints(sets[i], m_opt.degree, m_opt.interpolate, closed[i]);
        if (!c) {
            ++tooFew;
            continue;
        }
        if (const ObjectId id = ctx.doc.add(*c)) made.push_back(id);
    }
    if (made.empty())
        return {Step::State::Cancelled, {},
                "Too few points: a curve needs at least 2 (3 when closed), none at the same place as the one before. "
                "No curve made."};
    remembered(m_polyline) = m_opt;
    ctx.doc.clearPointSelection();
    ctx.doc.setSelection(made);
    std::string msg = std::to_string(made.size()) + (made.size() == 1 ? " curve made." : " curves made.");
    if (m_opt.interpolate && m_opt.degree != 1 && m_opt.degree != 3) msg += " Curves through the points are degree 3.";
    if (tooFew) msg += " " + std::to_string(tooFew) + " with too few points skipped.";
    return {Step::State::Done, {}, msg};
}

// ---- LineThroughPt

Step LineThroughPtCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    Prompt p;
    p.text = "Select points or point clouds to fit a line through. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step LineThroughPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return run(ctx);
    Prompt p;
    p.text = "Select points or point clouds to fit a line through. Press Enter when done";
    p.selectObjects = true;
    return cont(p, "Select points in a viewport, then press Enter.");
}

Step LineThroughPtCommand::run(CommandContext& ctx)
{
    std::vector<ON_3dPoint> points;
    std::vector<const ON_PointCloud*> clouds;
    selectedPoints(ctx.doc, points, clouds);
    for (const ON_PointCloud* pc : clouds) points.insert(points.end(), pc->m_P.Array(), pc->m_P.Array() + pc->m_P.Count());
    ON_Line line;
    double off = 0;
    if (points.size() < 2 || !fitLine(points, line, off))
        return {Step::State::Cancelled, {}, "A line needs at least 2 points at different places. No line made."};
    const ObjectId id = ctx.doc.add(ON_LineCurve(line));
    ctx.doc.clearPointSelection();
    ctx.doc.setSelection({id});
    return {Step::State::Done, {},
            "Line through " + std::to_string(points.size()) + " points; the farthest is " + lengthText(ctx.doc, off, 3) +
                " off it."};
}

}  // namespace dn

DN_COMMAND("CurveThroughPt", dn::CurveThroughPtCommand(false))
DN_COMMAND("CurveThroughPolyline", dn::CurveThroughPtCommand(true))
DN_COMMAND("LineThroughPt", dn::LineThroughPtCommand())
