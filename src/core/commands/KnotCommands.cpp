// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "KnotCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>

#include "core/CurveMath.h"
#include "core/KnotEdit.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

const char* const kDirections[3] = {"U", "V", "Both"};

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// How near a click has to be to count as on an existing knot.
double nearKnot(const ON_Geometry& g, double tol)
{
    return std::max(2 * tol, 0.005 * g.BoundingBox().Diagonal().Length());
}

double nearestCurveParam(const ON_NurbsCurve& c, const ON_3dPoint& p)
{
    return closestParameter(c, p);
}

// The interior knot of the curve closest to a point, if any; `distance` is how far it is.
std::optional<double> closestKnot(const ON_NurbsCurve& c, const ON_3dPoint& p, double& distance)
{
    std::optional<double> best;
    distance = 1e300;
    for (double k : interiorKnots(c)) {
        const double d = c.PointAt(k).DistanceTo(p);
        if (d < distance) {
            distance = d;
            best = k;
        }
    }
    return best;
}

// The knot line on a surface in parameter `dir` closest to the parameters (u, v).
std::optional<double> closestKnotLine(const ON_NurbsSurface& s, int dir, double u, double v, double& distance)
{
    std::optional<double> best;
    distance = 1e300;
    const ON_3dPoint p = s.PointAt(u, v);
    for (double k : interiorKnots(s, dir)) {
        const double d = (dir == 0 ? s.PointAt(k, v) : s.PointAt(u, k)).DistanceTo(p);
        if (d < distance) {
            distance = d;
            best = k;
        }
    }
    return best;
}

}  // namespace

Prompt KnotEditCommand::prompt() const
{
    Prompt p;
    if (!m_object) {
        p.text = adding() ? "Select a curve or surface to add knots to" : "Select a curve or surface to remove knots from";
        p.pickCurve = true;
        p.pickFaces = true;
        return p;
    }
    p.boxGroups = m_groups;
    if (m_isCurve) {
        p.text = adding() ? "Click where to add a knot. Press Enter when done" : "Click or box the knots to remove. Press Enter when done";
        p.pickCurve = true;
        if (adding()) p.options = {{"Automatic", ""}};
        return p;
    }
    p.text = adding() ? "Click where to add a knot. Press Enter when done" : "Click or box the knot lines to remove. Press Enter when done";
    p.hoverFace = std::make_pair(std::uint64_t(m_object), 0);
    p.options = {{"Direction", kDirections[m_direction]}};
    if (adding()) p.options.push_back({"Automatic", ""});
    return p;
}

Step KnotEditCommand::start(CommandContext& ctx, const std::string&)
{
    const auto selected = ctx.doc.selected();
    ctx.doc.clearSelection();
    if (selected.size() == 1) return take(ctx, selected[0]);
    return cont(prompt());
}

Step KnotEditCommand::take(CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    if (!o) return cont(prompt());
    const std::string why = knotEditRefusal(*o->geometry);
    if (!why.empty()) return cont(prompt(), why);
    m_object = id;
    m_isCurve = ON_Curve::Cast(o->geometry.get()) != nullptr;
    refreshGroups(ctx);
    return cont(prompt());
}

void KnotEditCommand::refreshGroups(const CommandContext& ctx)
{
    m_groups.clear();
    m_groupKnots.clear();
    if (adding() || !m_object) return;
    const Object* o = ctx.doc.find(m_object);
    if (!o) return;
    if (m_isCurve) {
        const auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        if (!c) return;
        for (double k : interiorKnots(*c)) {
            m_groups.push_back({c->PointAt(k)});
            m_groupKnots.push_back(k);
        }
        return;
    }
    ON_NurbsSurface n;
    if (!surfaceForm(*ON_Brep::Cast(o->geometry.get()), n)) return;
    const int dir = m_direction, along = 1 - dir;
    for (double k : interiorKnots(n, dir)) {
        std::vector<ON_3dPoint> line;
        for (int i = 0; i <= 32; ++i) {
            const double t = n.Domain(along).ParameterAt(i / 32.0);
            line.push_back(dir == 0 ? n.PointAt(k, t) : n.PointAt(t, k));
        }
        m_groups.push_back(std::move(line));
        m_groupKnots.push_back(k);
    }
}

Step KnotEditCommand::removeGroups(CommandContext& ctx, const std::vector<int>& groups)
{
    const Object* o = ctx.doc.find(m_object);
    if (!o) return {Step::State::Cancelled, {}, {}};
    if (groups.empty()) return cont(prompt(), "The box took in no knots.");
    std::vector<double> knots;
    for (int g : groups)
        if (g >= 0 && g < int(m_groupKnots.size())) knots.push_back(m_groupKnots[size_t(g)]);
    std::sort(knots.rbegin(), knots.rend());
    std::string why, count;
    int removed = 0;
    double total = 0;
    if (m_isCurve) {
        auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        for (double k : knots) {
            double dev = 0;
            if (!removeKnot(*c, k, dev, why)) break;
            ++removed;
            total += dev;
        }
        if (removed) ctx.doc.replace(m_object, *c);
        count = std::to_string(c->CVCount());
    } else {
        const auto* b = ON_Brep::Cast(o->geometry.get());
        ON_NurbsSurface n;
        surfaceForm(*b, n);
        for (double k : knots) {
            double dev = 0;
            if (!removeKnot(n, m_direction, k, dev, why)) break;
            ++removed;
            total += dev;
        }
        count = std::to_string(n.CVCount(0)) + " x " + std::to_string(n.CVCount(1));
        if (removed) {
            auto out = brepWithForm(*b, n, ctx.doc.absoluteTolerance());
            if (!out) return cont(prompt(), "The surface could not be changed.");
            ctx.doc.replace(m_object, *out);
        }
    }
    if (!removed) return cont(prompt(), why);
    m_changed = true;
    refreshGroups(ctx);
    std::string msg = "Removed " + std::to_string(removed) + (removed == 1 ? " knot." : " knots.") + " Maximum deviation " + lengthText(ctx.doc, total, 4) + ". " + count + " control points.";
    if (!why.empty()) msg += " " + why;
    return cont(prompt(), msg);
}

Step KnotEditCommand::automatic(CommandContext& ctx)
{
    const Object* o = ctx.doc.find(m_object);
    if (!o) return {Step::State::Cancelled, {}, {}};
    int added = 0;
    std::string why;
    bool raised = false;
    auto midpoints = [](std::vector<double> knots, const ON_Interval& d) {
        knots.insert(knots.begin(), d.Min());
        knots.push_back(d.Max());
        std::vector<double> mid;
        for (size_t i = 0; i + 1 < knots.size(); ++i) mid.push_back(0.5 * (knots[i] + knots[i + 1]));
        return mid;
    };
    if (m_isCurve) {
        auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        for (double t : midpoints(interiorKnots(*c), c->Domain()))
            if (insertKnot(*c, t, raised, why)) ++added;
        ctx.doc.replace(m_object, *c);
    } else {
        const auto* b = ON_Brep::Cast(o->geometry.get());
        ON_NurbsSurface n;
        surfaceForm(*b, n);
        for (int dir = 0; dir < 2; ++dir) {
            if (m_direction != 2 && m_direction != dir) continue;
            for (double t : midpoints(interiorKnots(n, dir), n.Domain(dir)))
                if (insertKnot(n, dir, t, raised, why)) ++added;
        }
        auto out = brepWithForm(*b, n, ctx.doc.absoluteTolerance());
        if (!out) return cont(prompt(), "The surface could not be changed.");
        ctx.doc.replace(m_object, *out);
    }
    m_changed = m_changed || added > 0;
    return cont(prompt(), "Added " + std::to_string(added) + (added == 1 ? " knot." : " knots."));
}

Step KnotEditCommand::pick(CommandContext& ctx, const ON_3dPoint& at)
{
    const Object* o = ctx.doc.find(m_object);
    if (!o) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    std::string msg;
    bool raised = false;
    char buf[120];
    if (m_isCurve) {
        auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        double distance = 0;
        const auto knot = closestKnot(*c, at, distance);
        if (adding()) {
            const double t = knot && distance < nearKnot(*c, tol) ? *knot : nearestCurveParam(*c, at);
            if (!insertKnot(*c, t, raised, why)) return cont(prompt(), why);
            msg = raised ? "That knot is now repeated." : "Added a knot.";
        } else {
            if (!knot) return cont(prompt(), "This curve has no knots between its ends.");
            double dev = 0;
            if (!removeKnot(*c, *knot, dev, why)) return cont(prompt(), why);
            std::snprintf(buf, sizeof buf, "Removed a knot. Maximum deviation %s.", lengthText(ctx.doc, dev, 4).c_str());
            msg = buf;
        }
        msg += " " + std::to_string(c->CVCount()) + " control points.";
        ctx.doc.replace(m_object, *c);
    } else {
        const auto* b = ON_Brep::Cast(o->geometry.get());
        ON_NurbsSurface n;
        surfaceForm(*b, n);
        double u = 0, v = 0;
        nearestOnSurface(n, at, u, v);
        if (adding()) {
            for (int dir = 0; dir < 2; ++dir) {
                if (m_direction != 2 && m_direction != dir) continue;
                double distance = 0;
                const auto knot = closestKnotLine(n, dir, u, v, distance);
                const double t = knot && distance < nearKnot(n, tol) ? *knot : (dir == 0 ? u : v);
                if (!insertKnot(n, dir, t, raised, why)) return cont(prompt(), why);
            }
            msg = raised ? "That knot is now repeated." : "Added a knot.";
        } else {
            double distance = 0;
            const auto knot = closestKnotLine(n, m_direction, u, v, distance);
            if (!knot) return cont(prompt(), "This surface has no knots between its ends in that direction.");
            double dev = 0;
            if (!removeKnot(n, m_direction, *knot, dev, why)) return cont(prompt(), why);
            std::snprintf(buf, sizeof buf, "Removed a knot. Maximum deviation %s.", lengthText(ctx.doc, dev, 4).c_str());
            msg = buf;
        }
        msg += " " + std::to_string(n.CVCount(0)) + " x " + std::to_string(n.CVCount(1)) + " control points.";
        auto out = brepWithForm(*b, n, tol);
        if (!out) return cont(prompt(), "The surface could not be changed.");
        ctx.doc.replace(m_object, *out);
    }
    m_changed = true;
    refreshGroups(ctx);
    return cont(prompt(), msg);
}

Step KnotEditCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return {m_changed ? Step::State::Done : Step::State::Cancelled, {}, {}};
    if (!m_object) {
        if (in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) {
            if (!in.object) return cont(prompt());
            return take(ctx, in.object);
        }
        return cont(prompt(), "Click a curve or a surface.");
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "direction") && !m_isCurve) {
            m_direction = (m_direction + 1) % (adding() ? 3 : 2);
            refreshGroups(ctx);
            return cont(prompt());
        }
        if (isOption(in.text, "automatic") && adding()) return automatic(ctx);
        // A typed point, as InsertControlPoint takes (修正 2026-11-19, batch 29A): the nearest place on the curve or
        // surface, as a click there.
        if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return pick(ctx, *p);
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind == Input::Kind::Groups) {
        std::vector<int> groups;
        for (const auto& part : in.parts) groups.push_back(part.second);
        return removeGroups(ctx, groups);
    }
    if (m_isCurve && in.kind == Input::Kind::Curve) {
        if (in.object != m_object) return cont(prompt(), "Click on the curve being changed.");
        return pick(ctx, in.point);
    }
    if (in.kind == Input::Kind::Point && in.point.IsValid()) return pick(ctx, in.point);
    return cont(prompt());
}

Preview KnotEditCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_object) return pv;
    const Object* o = ctx.doc.find(m_object);
    if (!o) return pv;
    pv.highlight = true;
    const double tol = ctx.doc.absoluteTolerance();
    if (m_isCurve) {
        const auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        if (!c) return pv;
        for (double k : interiorKnots(*c)) pv.dots.push_back(c->PointAt(k));
        if (cursor.IsValid()) {
            double distance = 0;
            const auto knot = closestKnot(*c, cursor, distance);
            if (!adding()) {
                if (knot) pv.markers.push_back(c->PointAt(*knot));
            } else {
                pv.markers.push_back(c->PointAt(knot && distance < nearKnot(*c, tol) ? *knot : nearestCurveParam(*c, cursor)));
            }
        }
        return pv;
    }
    for (const auto& line : m_groups) pv.guides.push_back(line);  // the knot lines that can be boxed
    if (!cursor.IsValid()) return pv;
    ON_NurbsSurface n;
    if (!surfaceForm(*ON_Brep::Cast(o->geometry.get()), n)) return pv;
    double u = 0, v = 0;
    nearestOnSurface(n, cursor, u, v);
    for (int dir = 0; dir < 2; ++dir) {
        if (m_direction != 2 && m_direction != dir) continue;
        double distance = 0;
        const auto knot = closestKnotLine(n, dir, u, v, distance);
        double value = dir == 0 ? u : v;
        if (adding()) {
            if (knot && distance < nearKnot(n, tol)) value = *knot;
        } else {
            if (!knot) continue;
            value = *knot;
        }
        // IsoCurve's first argument is the direction the line runs in.
        if (ON_Curve* line = n.IsoCurve(1 - dir, value)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(line));
    }
    return pv;
}

// ---- ChangeDegree

int& ChangeDegreeCommand::field(Field f)
{
    return f == Field::Degree ? m_degree : f == Field::UDegree ? m_uDegree : m_vDegree;
}

Prompt ChangeDegreeCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select curves and surfaces to change the degree of. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    if (m_stage == Stage::Value) {
        p.text = m_field == Field::Degree ? "New degree" : m_field == Field::UDegree ? "New degree in U" : "New degree in V";
        return p;
    }
    p.text = m_curves.empty() ? "Press Enter to apply" : "New degree, or Enter to apply";
    if (!m_curves.empty()) p.options.push_back({"Degree", std::to_string(m_degree)});
    if (!m_surfaces.empty()) {
        p.options.push_back({"UDegree", std::to_string(m_uDegree)});
        p.options.push_back({"VDegree", std::to_string(m_vDegree)});
    }
    return p;
}

Step ChangeDegreeCommand::start(CommandContext& ctx, const std::string&)
{
    const auto selected = ctx.doc.selected();
    if (!selected.empty()) return take(ctx, selected);
    return cont(prompt());
}

Step ChangeDegreeCommand::take(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::string skipped;
    int skips = 0;
    for (ObjectId id : ids) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const std::string why = knotEditRefusal(*o->geometry);
        if (!why.empty()) {
            skipped = why;
            ++skips;
            continue;
        }
        if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
            if (m_curves.empty())
                if (const auto n = curveForm(*c)) m_degree = n->Degree();
            m_curves.push_back(id);
        } else {
            ON_NurbsSurface n;
            if (m_surfaces.empty() && surfaceForm(*ON_Brep::Cast(o->geometry.get()), n)) {
                m_uDegree = n.Degree(0);
                m_vDegree = n.Degree(1);
            }
            m_surfaces.push_back(id);
        }
    }
    ctx.doc.clearSelection();
    if (m_curves.empty() && m_surfaces.empty()) return {Step::State::Cancelled, {}, skipped};
    m_stage = Stage::Settings;
    std::string msg = recompute(ctx);
    if (skips) msg = std::to_string(skips) + (skips == 1 ? " object" : " objects") + " skipped: " + skipped + " " + msg;
    return cont(prompt(), msg);
}

std::string ChangeDegreeCommand::recompute(const CommandContext& ctx)
{
    m_results.clear();
    m_problem.clear();
    double deviation = 0;
    std::string count;
    for (ObjectId id : m_curves) {
        auto c = curveForm(*ON_Curve::Cast(ctx.doc.find(id)->geometry.get()));
        double dev = 0;
        if (!changeDegree(*c, m_degree, dev, m_problem)) {
            m_results.clear();
            return m_problem;
        }
        deviation = std::max(deviation, dev);
        if (count.empty()) count = std::to_string(c->CVCount());
        m_results.push_back({id, std::move(c)});
    }
    for (ObjectId id : m_surfaces) {
        const auto* b = ON_Brep::Cast(ctx.doc.find(id)->geometry.get());
        ON_NurbsSurface n;
        surfaceForm(*b, n);
        double du = 0, dv = 0;
        if (!changeDegree(n, 0, m_uDegree, du, m_problem) || !changeDegree(n, 1, m_vDegree, dv, m_problem)) {
            m_results.clear();
            return m_problem;
        }
        deviation = std::max(deviation, du + dv);
        if (count.empty()) count = std::to_string(n.CVCount(0)) + " x " + std::to_string(n.CVCount(1));
        auto out = brepWithForm(*b, n, ctx.doc.absoluteTolerance());
        if (!out) {
            m_problem = "The surface could not be changed.";
            m_results.clear();
            return m_problem;
        }
        m_results.push_back({id, std::move(out)});
    }
    return count + " control points. Maximum deviation " + lengthText(ctx.doc, deviation, 4) + ".";
}

Step ChangeDegreeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage != Stage::Value) return {Step::State::Cancelled, {}, {}};
        m_stage = Stage::Settings;
        return cont(prompt());
    }
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
            return take(ctx, ctx.doc.selected());
        }
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    auto setValue = [&](Field f, double v) {
        if (v < 1 || v > 11) return cont(prompt(), "The degree must be from 1 to 11.");
        field(f) = int(std::lround(v));
        m_stage = Stage::Settings;
        const std::string msg = recompute(ctx);
        return cont(prompt(), msg);
    };
    if (m_stage == Stage::Value) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v) return cont(prompt(), "Type a number from 1 to 11.");
        return setValue(m_field, *v);
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_results.empty()) return cont(prompt(), m_problem.empty() ? "Nothing to change." : m_problem);
        for (auto& [id, g] : m_results) ctx.doc.replace(id, *g);
        return {Step::State::Done, {}, {}};
    }
    if (in.kind == Input::Kind::Text) {
        for (const auto& [name, f] : {std::pair<const char*, Field>{"UDegree", Field::UDegree}, {"VDegree", Field::VDegree}, {"Degree", Field::Degree}}) {
            if (f == Field::Degree ? m_curves.empty() : m_surfaces.empty()) continue;
            if (isOption(in.text, name)) {
                m_field = f;
                m_stage = Stage::Value;
                return cont(prompt());
            }
        }
        if (const auto v = parseNumber(in.text); v && !m_curves.empty()) return setValue(Field::Degree, *v);
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    return cont(prompt());
}

Preview ChangeDegreeCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, g] : m_results) {
        pv.quiet.push_back(id);
        for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
    }
    pv.highlight = !m_results.empty();
    return pv;
}

}  // namespace dn
