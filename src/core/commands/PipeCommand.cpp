// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PipeCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/History.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

// Kept while the program runs (docs/commands/pipe.md, item 3). Cap starts at Flat on every run.
double s_radius = 1;

const char* capName(PipeCap c) { return c == PipeCap::Flat ? "Flat" : c == PipeCap::Round ? "Round" : "None"; }

// Where along the curve (0 at its start, 1 at its end, by parameter) the point nearest `p` is.
double fractionAt(const ON_Curve& c, const ON_3dPoint& p)
{
    const double t = closestParameter(c, p);
    return c.Domain().NormalizedParameterAt(t);
}

// History (docs/commands/history.md): a pipe again along each path as it is now. `numbers`: the radii between, as
// (fraction along the path, radius) pairs (one path only).
std::vector<std::unique_ptr<ON_Geometry>> pipeAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                    double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    for (const ON_Geometry* g : parents) {
        const auto* c = ON_Curve::Cast(g);
        if (!c) {
            out.push_back(nullptr);
            continue;
        }
        std::vector<std::pair<ON_3dPoint, double>> radii = {{c->PointAtStart(), r.value("start", 1)}};
        if (!c->IsClosed()) radii.push_back({c->PointAtEnd(), r.value("end", 1)});
        if (parents.size() == 1)
            for (size_t k = 0; k + 1 < r.numbers.size(); k += 2)
                radii.push_back({c->PointAt(c->Domain().ParameterAt(r.numbers[k])), r.numbers[k + 1]});
        PipeResult p = makePipe(*c, radii, PipeCap(int(r.value("cap"))), tol);
        if (!p.brep) why = p.error;
        out.push_back(std::move(p.brep));
    }
    return out;
}

}  // namespace

Step PipeCommand::cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

const ON_Curve* PipeCommand::path(const CommandContext& ctx, ObjectId id) const
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

bool PipeCommand::allClosed(const CommandContext& ctx) const
{
    for (ObjectId id : m_paths)
        if (const ON_Curve* c = path(ctx, id); c && !c->IsClosed()) return false;
    return !m_paths.empty();
}

Prompt PipeCommand::prompt() const
{
    Prompt p;
    auto r = [&](double v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", m_diameter ? 2 * v : v);
        return std::string(buf);
    };
    const char* what = m_diameter ? "diameter" : "radius";
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select curves for the pipe. Press Enter when done";
        p.selectObjects = true;
        return p;  // (options can still be typed here)
    case Stage::Start: p.text = std::string("Start ") + what + " <" + r(m_start) + ">"; break;
    case Stage::End: p.text = std::string("End ") + what + " <" + r(m_start) + ">"; break;
    case Stage::Point: p.text = std::string("Point for the next ") + what + ". Press Enter when done"; break;
    case Stage::Radius: {
        const double last = m_between.empty() ? m_end : m_between.back().second;
        p.text = std::string("The ") + what + " there <" + r(last) + ">";
        break;
    }
    }
    p.options = {{"Diameter", m_diameter ? "Yes" : "No"}, {"Cap", capName(m_cap)}, {"Thick", "No"}};
    return p;
}

bool PipeCommand::option(const std::string& typed)
{
    if (isOption(typed, "diameter")) m_diameter = !m_diameter;
    else if (isOption(typed, "cap")) m_cap = m_cap == PipeCap::Flat ? PipeCap::Round : m_cap == PipeCap::Round ? PipeCap::None : PipeCap::Flat;
    else if (isOption(typed, "flat")) m_cap = PipeCap::Flat;
    else if (isOption(typed, "round") || isOption(typed, "rounded")) m_cap = PipeCap::Round;
    else if (isOption(typed, "none")) m_cap = PipeCap::None;
    else return false;
    return true;
}

Step PipeCommand::start(CommandContext& ctx, const std::string& args)
{
    // The flyout's two buttons start it with a given end.
    const std::string a = lower(args);
    if (a.find("flat") != std::string::npos) m_cap = PipeCap::Flat;
    if (a.find("round") != std::string::npos) m_cap = PipeCap::Round;
    m_start = m_end = s_radius;
    for (ObjectId id : ctx.doc.selected())
        if (path(ctx, id)) m_paths.push_back(id);
    if (!m_paths.empty()) m_stage = Stage::Start;
    return cont();
}

std::optional<double> PipeCommand::radiusFrom(const Input& in, const ON_3dPoint& from, const CommandContext& ctx,
                                              std::string& why) const
{
    const double tol = ctx.doc.absoluteTolerance();
    double r = 0;
    if (in.kind == Input::Kind::Point) {
        r = in.point.DistanceTo(from);
    } else if (auto n = parseNumber(in.text)) {
        r = m_diameter ? *n / 2 : *n;
    } else if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
        r = p->DistanceTo(from);
    } else {
        why = "Unknown input: \"" + in.text + "\"";
        return std::nullopt;
    }
    if (!(r > tol)) {
        why = "The radius must be more than zero.";
        return std::nullopt;
    }
    return r;
}

Step PipeCommand::afterStart(CommandContext& ctx)
{
    m_end = m_start;
    if (!allClosed(ctx)) {
        m_stage = Stage::End;
        return cont();
    }
    // A ring has no ends: radii between are still possible on a single path.
    if (m_paths.size() == 1) {
        m_stage = Stage::Point;
        return cont();
    }
    return make(ctx);
}

Step PipeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "thick")) return cont("A hollow pipe (Thick) is not available yet.");
        if (option(in.text)) return cont();
    }
    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont("Select curves in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (path(ctx, id)) m_paths.push_back(id);
        if (m_paths.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
        m_stage = Stage::Start;
        return cont();
    }
    const ON_Curve* first = path(ctx, m_paths.front());
    if (!first) return {Step::State::Cancelled, {}, {}};
    std::string why;
    switch (m_stage) {
    case Stage::Select: break;
    case Stage::Start: {
        if (in.kind == Input::Kind::Enter) return afterStart(ctx);
        const auto r = radiusFrom(in, first->PointAtStart(), ctx, why);
        if (!r) return cont(why);
        m_start = s_radius = *r;
        return afterStart(ctx);
    }
    case Stage::End: {
        if (in.kind != Input::Kind::Enter) {
            const auto r = radiusFrom(in, first->PointAtEnd(), ctx, why);
            if (!r) return cont(why);
            m_end = *r;
        }
        if (m_paths.size() > 1) return make(ctx);  // radii between only for one path
        m_stage = Stage::Point;
        return cont();
    }
    case Stage::Point: {
        if (in.kind == Input::Kind::Enter) return make(ctx);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont("Pick a point on the curve.");
        m_point = first->PointAt(closestParameter(*first, *p));  // onto the path
        m_stage = Stage::Radius;
        return cont();
    }
    case Stage::Radius: {
        double r = m_between.empty() ? m_end : m_between.back().second;
        if (in.kind != Input::Kind::Enter) {
            const auto v = radiusFrom(in, m_point, ctx, why);
            if (!v) return cont(why);
            r = *v;
        }
        m_between.push_back({m_point, r});
        m_stage = Stage::Point;
        return cont();
    }
    }
    return cont();
}

Step PipeCommand::make(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    int made = 0;
    std::string msg;
    std::vector<ObjectId> ids, used;  // history: one result per path (docs/commands/history.md)
    HistoryRecord h;
    h.command = "Pipe";
    h.values = {{"start", m_start}, {"end", m_end}, {"cap", double(int(m_cap))}};
    for (ObjectId id : m_paths) {
        const ON_Curve* c = path(ctx, id);
        if (!c) continue;
        used.push_back(id);
        ids.push_back(0);
        if (m_paths.size() == 1)
            for (const auto& [p, rad] : m_between) h.numbers.insert(h.numbers.end(), {fractionAt(*c, p), rad});
        std::vector<std::pair<ON_3dPoint, double>> radii = {{c->PointAtStart(), m_start}};
        if (!c->IsClosed()) radii.push_back({c->PointAtEnd(), m_end});
        if (m_paths.size() == 1) radii.insert(radii.end(), m_between.begin(), m_between.end());
        PipeResult r = makePipe(*c, radii, m_cap, tol);
        if (!r.brep) {
            msg = r.error;
            continue;
        }
        if (!r.warning.empty()) msg = r.warning;
        ids.back() = ctx.doc.add(*r.brep);
        ++made;
    }
    if (made == 0) return {Step::State::Cancelled, {}, msg.empty() ? "No pipe could be made." : msg};
    if (recordHistory(ctx.doc, ids, used, h)) msg += std::string(msg.empty() ? "" : " ") + "History recorded.";
    return {Step::State::Done, {}, msg};
}

Preview PipeCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    // Circles where the radii are given (the pipe's outline at those places), and the one the cursor sets.
    Preview pv;
    if (m_stage == Stage::Select) return pv;
    auto ring = [&](const ON_Curve& c, const ON_3dPoint& at, double r) {
        const double t = closestParameter(c, at);
        ON_3dVector T = c.TangentAt(t);
        if (!(r > 0) || !T.Unitize()) return;
        const ON_Plane pl(c.PointAt(t), T);
        pv.shapes.push_back(circleGuide(pl.origin, T, pl.xaxis, r));
    };
    const bool live = cursor.IsValid();
    for (ObjectId id : m_paths) {
        const ON_Curve* c = path(ctx, id);
        if (!c) continue;
        double start = m_start, end = m_stage == Stage::Start ? m_start : m_end;
        if (live && m_stage == Stage::Start) start = end = cursor.DistanceTo(c->PointAtStart());
        if (live && m_stage == Stage::End) end = cursor.DistanceTo(c->PointAtEnd());
        ring(*c, c->PointAtStart(), start);
        if (!c->IsClosed()) ring(*c, c->PointAtEnd(), end);
    }
    if (const ON_Curve* c = path(ctx, m_paths.front())) {
        for (const auto& [p, r] : m_between) ring(*c, p, r);
        if (m_stage == Stage::Radius) {
            pv.markers.push_back(m_point);
            if (live) ring(*c, m_point, cursor.DistanceTo(m_point));
        }
    }
    return pv;
}

}  // namespace dn

DN_HISTORY("Pipe", dn::pipeAgain)
